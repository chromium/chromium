// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/actor_task.h"

#include <memory>
#include <optional>
#include <ostream>
#include <utility>
#include <variant>

#include "base/auto_reset.h"
#include "base/barrier_callback.h"
#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/map_util.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/weak_ptr.h"
#include "base/no_destructor.h"
#include "base/notreached.h"
#include "base/state_transitions.h"
#include "base/strings/to_string.h"
#include "base/task/sequenced_task_runner.h"
#include "build/build_config.h"
#include "chrome/browser/actor/action_tracker_for_metrics.h"
#include "chrome/browser/actor/actor_flow_delegate.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_metrics.h"
#include "chrome/browser/actor/actor_surface_registry.h"
#include "chrome/browser/actor/actor_user_request.h"
#include "chrome/browser/actor/actor_util.h"
#include "chrome/browser/actor/actuation_flow_logger.h"
#include "chrome/browser/actor/enterprise_policy_checker.h"
#include "chrome/browser/actor/execution_engine.h"
#include "chrome/browser/actor/javascript_dialog_interceptor.h"
#include "chrome/browser/actor/tab_observation_strategy.h"
#include "chrome/browser/actor/tools/tool_result.h"
#include "chrome/browser/actor/ui/event_dispatcher.h"
#include "chrome/browser/glic/public/glic_perf_traits_tracker.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/actor.mojom-forward.h"
#include "chrome/common/actor/action_result.h"
#include "chrome/common/actor_webui.mojom.h"
#include "chrome/common/chrome_features.h"
#include "components/actor/core/actor_features.h"
#include "components/actor/core/actor_surface.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/actor_ui_mode.h"
#include "components/actor/core/journal_details_builder.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/actor/transport/proto/actuation_transport.pb.h"
#include "components/performance_manager/public/decorators/page_live_state_decorator.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/page.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/buildflags.h"
#include "third_party/abseil-cpp/absl/functional/overload.h"
#include "ui/gfx/geometry/size.h"

namespace actor {

namespace {

void MaybeRunLater(base::OnceClosure task) {
  // TODO(b/461256502): This killswitch-guarded change made it so the doesn't
  // re-post the reply from Act() but this means (to ensure consistent async
  // behavior) we need to PostTask the cases where we would otherwise run the
  // callback synchronously. Once this killswitch is removed this function can
  // be renamed to RunLater.
  if (base::FeatureList::IsEnabled(
          actor::kGlicPerformActionsReturnsBeforeStateChange)) {
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, std::move(task));
  } else {
    std::move(task).Run();
  }
}

bool IsStateActorControlledAndNotWaiting(ActorTask::State state) {
  return (state == ActorTask::State::kCreated ||
          state == ActorTask::State::kActing ||
          state == ActorTask::State::kReflecting);
}

bool IsStateActorControlled(ActorTask::State state) {
  return IsStateActorControlledAndNotWaiting(state) ||
         // Although waiting on the user, this state is used when the user can
         // only interact with the client. i.e. The user cannot interact with
         // the task's tabs in this state so it is still considered to be under
         // the client's control.
         state == ActorTask::State::kWaitingOnUser;
}

bool IsInterruptedState(ActorTask::State state) {
  return (state == ActorTask::State::kWaitingOnUser ||
          state == ActorTask::State::kPausedByActor ||
          state == ActorTask::State::kPausedByUser);
}

void SetFocusState(content::WebContents* contents,
                   std::optional<bool> focus_state) {
  if (content::RenderWidgetHostView* view =
          contents->GetRenderWidgetHostView()) {
    if (content::RenderWidgetHost* host = view->GetRenderWidgetHost()) {
      // If a new state was provided, use that. Otherwise us the state from
      // the view.
      bool new_state = focus_state.value_or(view->HasFocus());
      if (new_state) {
        host->Focus();
      } else {
        host->Blur();
      }
    }
  }
}

// Drops pre-existing main-frame navigations so they cannot commit ungated once
// the surface enters actor control or transient observation.
void StopPendingMainFrameNavigation(content::WebContents* contents) {
  if (contents && contents->HasUncommittedNavigationInPrimaryMainFrame()) {
    content::NavigationEntry* pending_entry =
        contents->GetController().GetPendingEntry();
    if (!pending_entry || !pending_entry->GetURL().IsAboutBlank()) {
      contents->Stop();
    }
  }
}

ActuationFlowLogger::TaskDisposition ToTaskDisposition(
    ActorTask::StoppedReason reason) {
  using ActuationTurnMetadata = ActuationFlowLogger::ActuationTurnMetadata;
  switch (reason) {
    case ActorTask::StoppedReason::kStoppedByUser:
      return ActuationTurnMetadata::USER_STOP_BUTTON;
    case ActorTask::StoppedReason::kUserStartedNewChat:
      return ActuationTurnMetadata::USER_START_NEW_CHAT;
    case ActorTask::StoppedReason::kUserLoadedPreviousChat:
      return ActuationTurnMetadata::USER_SWITCH_TO_PREVIOUS_CHAT;
    case ActorTask::StoppedReason::kTabDetached:
    case ActorTask::StoppedReason::kUserNavigatedAway:
    case ActorTask::StoppedReason::kShutdown:
      return ActuationTurnMetadata::BROWSER_STOP;
    case ActorTask::StoppedReason::kTimeout:
    case ActorTask::StoppedReason::kTaskComplete:
    case ActorTask::StoppedReason::kModelError:
    case ActorTask::StoppedReason::kChromeFailure:
    case ActorTask::StoppedReason::kAbortedByPolicy:
      return ActuationTurnMetadata::UNSPECIFIED_TASK_DISPOSITION;
  }
}

}  // namespace

ActorTask::ActorControlledTabState::LastNonErrorOriginObserver::
    LastNonErrorOriginObserver() = default;
ActorTask::ActorControlledTabState::LastNonErrorOriginObserver::
    ~LastNonErrorOriginObserver() = default;

void ActorTask::ActorControlledTabState::LastNonErrorOriginObserver::
    StartObserving(content::WebContents* contents) {
  Observe(contents);
  if (contents) {
    content::RenderFrameHost* main_frame = contents->GetPrimaryMainFrame();
    if (main_frame && !main_frame->IsErrorDocument()) {
      last_non_error_origin_ = main_frame->GetLastCommittedOrigin();
      return;
    }
  }
  last_non_error_origin_ = url::Origin();
}

void ActorTask::ActorControlledTabState::LastNonErrorOriginObserver::
    ObservePreservingOrigin(content::WebContents* contents) {
  Observe(contents);
}

void ActorTask::ActorControlledTabState::LastNonErrorOriginObserver::
    PrimaryPageChanged(content::Page& page) {
  content::RenderFrameHost& main_document = page.GetMainDocument();
  if (!main_document.IsErrorDocument()) {
    last_non_error_origin_ = main_document.GetLastCommittedOrigin();
  }
}

void ActorTask::ActorControlledTabState::LastNonErrorOriginObserver::
    AboutToBeDiscarded(content::WebContents* new_contents) {
  ObservePreservingOrigin(new_contents);
}

void ActorTask::ActorControlledTabState::LastNonErrorOriginObserver::
    WebContentsDestroyed() {
  last_non_error_origin_ = url::Origin();
}

ActorTask::ActorControlledTabState::ActorControlledTabState(
    ActorTask* task,
    ActorSurfaceHandle actor_surface_handle,
    bool stop_task_on_detach)
    : task(task),
      actor_surface_handle(actor_surface_handle),
      stop_task_on_detach(stop_task_on_detach) {}
ActorTask::ActorControlledTabState::~ActorControlledTabState() {
  // Stop observing the Webcontents immediately to prevent reentrant calls to
  // OnVisibilityChanged() when other members (e.g. `actuation_runner`) are
  // destroyed.
  Observe(nullptr);
  last_non_error_origin_observer.ObservePreservingOrigin(nullptr);
}

void ActorTask::ActorControlledTabState::SetContents(
    content::WebContents* contents) {
  Observe(contents);
}

void ActorTask::ActorControlledTabState::PrimaryPageChanged(
    content::Page& page) {
  content::WebContents* contents =
      content::WebContents::FromRenderFrameHost(&page.GetMainDocument());
  if (task->IsUnderActorControl()) {
    task->DidContentsEnterActorControl(this, contents);
  } else {
    task->DidContentsExitActorControl(this, contents);
  }
}

void ActorTask::ActorControlledTabState::OnVisibilityChanged(
    content::Visibility visibility) {
  if (!task->IsUnderActorControl()) {
    return;
  }
  task->UpdateVisibilityTimes();
  task->RecomputeHasVisibleTab();
}

void ActorTask::ActorControlledTabState::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  task->OnNavigationFinishedOnSurface(actor_surface_handle, *navigation_handle);
}

ActorTask::InternalState::PendingUserRequest::PendingUserRequest(
    UserRequest request,
    UserRequestResponseCallback on_response)
    : request(std::move(request)), on_response(std::move(on_response)) {}

ActorTask::InternalState::PendingUserRequest::PendingUserRequest(
    PendingUserRequest&&) noexcept = default;

ActorTask::InternalState::PendingUserRequest&
ActorTask::InternalState::PendingUserRequest::operator=(
    PendingUserRequest&&) noexcept = default;

ActorTask::InternalState::PendingUserRequest::~PendingUserRequest() = default;

ActorTask::ActorTask(base::PassKey<ActorKeyedService, ActorTask>,
                     ActorKeyedService& service,
                     TaskId id,
                     std::unique_ptr<ui::UiEventDispatcher> ui_event_dispatcher,
                     const TaskSourceInfo& source_info,
                     const EnterprisePolicyChecker* policy_checker,
                     const ActorTaskOptions& options)
    : service_(service),
      id_(id),
      source_info_(source_info),
      transport_session_id_(options.transport_session_id),
      create_time_(base::TimeTicks::Now()),
      action_tracker_for_metrics_(std::make_unique<ActionTrackerForMetrics>()),
      ui_event_dispatcher_(std::move(ui_event_dispatcher)),
      journal_(service_->GetJournal().GetSafeRef()),
      title_(options.webui_task_options
                 ? options.webui_task_options->title.value_or("")
                 : ""),
      duration_(options.webui_task_options &&
                        options.webui_task_options->duration ==
                            actor::webui::mojom::TaskDuration::kTransient
                    ? TaskDuration::kTransient
                    : TaskDuration::kDefault),
      feature_mode_(options.webui_task_options
                        ? options.webui_task_options->feature_mode.value_or(
                              glic::mojom::FeatureMode::kUnspecified)
                        : glic::mojom::FeatureMode::kUnspecified),
      skip_history_recording_(options.skip_history_recording),
      ui_options_(options.flow_delegate ? options.flow_delegate->GetUiOptions()
                                        : ActorTaskUiOptions()),
      glic_initial_invocation_source_(options.glic_initial_invocation_source),
      is_exclusive_(options.is_exclusive),
      can_interrupt_for_focus_(options.can_interrupt_for_focus),
      policy_checker_(*policy_checker),
      delegate_(options.delegate),
      flow_delegate_(options.flow_delegate) {
  CHECK(policy_checker);
  CHECK(!id_.is_null());
  flow_logger_ = ActuationFlowLogger::MaybeCreate(
      source_info_, options.transport_session_id.value_or(std::string()), id_,
      options.flow_log_sink);
  if (flow_logger_) {
    flow_logger_->LogCreateTask(options.initial_flow_turn_index);
  }
  execution_engine_ = ExecutionEngine::Create(*this, options.allowed_schemes);
}

ActorTask::~ActorTask() {
  // The owner of the ActorTasks (ActorKeyedService) should have stopped all
  // tasks already.
  CHECK(IsCompleted());
  ClearAllUserData();
}

// static
std::unique_ptr<ActorTask> ActorTask::CreateForTesting(
    ActorKeyedService& service,
    TaskId id,
    std::unique_ptr<ui::UiEventDispatcher> ui_event_dispatcher,
    const TaskSourceInfo& source_info,
    const EnterprisePolicyChecker* policy_checker,
    const ActorTaskOptions& options) {
  // Service-level creation options are handled by ActorKeyedService and are
  // ignored when constructing an ActorTask directly.
  CHECK(options.execution_mode == proto::TargetSurface::HEADED);
  CHECK(!options.agent_container_config.has_value());
  CHECK(!options.webui_task_options ||
        !options.webui_task_options->actuation_tab_id.has_value());
  CHECK(options.initial_actor_surfaces.empty());
  return std::make_unique<ActorTask>(base::PassKey<ActorTask>(), service, id,
                                     std::move(ui_event_dispatcher),
                                     source_info, policy_checker, options);
}

void ActorTask::SetConversation(TaskSourceInfo::Conversation conversation) {
  CHECK(!conversation.id.empty());
  CHECK(!source_info_.conversation.has_value() ||
            source_info_.conversation == conversation,
        base::NotFatalUntil::M161);
  source_info_.conversation = std::move(conversation);
}

ExecutionEngine& ActorTask::GetExecutionEngine() const {
  CHECK(execution_engine_);
  return *execution_engine_;
}

// static
ActorTask::State ActorTask::GetStateOf(const InternalState::Variant& state) {
  return std::visit(
      absl::Overload{
          [](const InternalState::Created&) { return State::kCreated; },
          [](const InternalState::Acting&) { return State::kActing; },
          [](const InternalState::Reflecting&) { return State::kReflecting; },
          [](const InternalState::Paused& s) {
            return s.by_actor ? State::kPausedByActor : State::kPausedByUser;
          },
          [](const InternalState::WaitingOnUser&) {
            return State::kWaitingOnUser;
          },
          [](const InternalState::Completed& s) {
            return GetTaskStateFromStoppedReason(s.reason);
          },
      },
      state);
}

ActorTask::State ActorTask::GetState() const {
  return GetStateOf(task_state_);
}

std::optional<ActorTask::InterruptReason> ActorTask::GetInterruptReason()
    const {
  const auto* waiting = std::get_if<InternalState::WaitingOnUser>(&task_state_);
  return waiting ? waiting->reason : std::nullopt;
}

std::optional<ActorTask::StoppedReason> ActorTask::stopped_reason() const {
  if (const auto* completed =
          std::get_if<InternalState::Completed>(&task_state_)) {
    return completed->reason;
  }
  return stopping_reason_;
}

bool ActorTask::IsExperimentalTriggering() const {
  return glic_initial_invocation_source_ ==
             glic::mojom::InvocationSource::kExperimentalTriggering ||
         feature_mode_ == glic::mojom::FeatureMode::kExperimentalTriggering ||
         source_info_.type == TaskSourceInfo::Client::kExperimentalActor;
}

base::WeakPtr<ActorTask> ActorTask::GetWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

Profile* ActorTask::GetProfile() const {
  return service_->GetProfile();
}

#if BUILDFLAG(IS_ANDROID)
void ActorTask::SetIsInPip(bool is_in_pip) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M161);
  is_in_pip_ = is_in_pip;
}
#endif

ActorUiMode ActorTask::GetUiMode() const {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M161);
  if (is_in_pip_) {
    return ActorUiMode::kPip;
  }
  return has_visible_tab_ ? ActorUiMode::kForeground : ActorUiMode::kBackground;
}

void ActorTask::SetState(State new_state) {
  switch (new_state) {
    case State::kCreated:
      TransitionTo(InternalState::Created{});
      return;
    case State::kActing:
      TransitionTo(InternalState::Acting{});
      return;
    case State::kReflecting:
      TransitionTo(InternalState::Reflecting{});
      return;
    case State::kPausedByActor:
      TransitionTo(
          InternalState::Paused{.by_actor = true, .taken_over = IsTakenOver()});
      return;
    case State::kPausedByUser:
      TransitionTo(InternalState::Paused{.by_actor = false,
                                         .taken_over = IsTakenOver()});
      return;
    case State::kWaitingOnUser:
      TransitionTo(InternalState::WaitingOnUser{});
      return;
    case State::kCancelled:
    case State::kFinished:
    case State::kFailed:
      // Terminal states require a `StoppedReason` and must enter via `Stop()`.
      NOTREACHED();
  }
  NOTREACHED();
}

void ActorTask::TransitionTo(InternalState::Variant next_state) {
  using enum State;
  const State old_state = GetState();
  const State new_state = GetStateOf(next_state);
  journal_->Log(GURL(), id(), "ActorTask::SetState",
                JournalDetailsBuilder()
                    .Add("current_state", ToString(old_state))
                    .Add("new_state", ToString(new_state))
                    .Build());
#if DCHECK_IS_ON()
  static const base::NoDestructor<base::StateTransitions<State>>
      allowed_transitions(base::StateTransitions<State>(
          {{kCreated,
            {kActing, kReflecting, kPausedByActor, kPausedByUser,
             kWaitingOnUser, kCancelled, kFinished, kFailed}},
           {kActing,
            {kReflecting, kPausedByActor, kPausedByUser, kCancelled, kFinished,
             kWaitingOnUser, kFailed}},
           {kReflecting,
            {kActing, kPausedByActor, kPausedByUser, kCancelled, kFinished,
             kWaitingOnUser, kFailed}},
           {kPausedByActor, {kReflecting, kCancelled, kFinished, kFailed}},
           {kPausedByUser, {kReflecting, kCancelled, kFinished, kFailed}},
           {kWaitingOnUser,
            {kActing, kReflecting, kPausedByActor, kPausedByUser, kCancelled,
             kFinished, kFailed}},
           {kCancelled, {}},
           {kFailed, {}},
           {kFinished, {}}}));
  if (new_state != old_state) {
    DCHECK_STATE_TRANSITION(allowed_transitions,
                            /*old_state=*/old_state,
                            /*new_state=*/new_state);
  }
#endif  // DCHECK_IS_ON()

  action_tracker_for_metrics_->WillMoveToState(new_state);

  const base::TimeDelta old_state_duration = current_state_timer_.Elapsed();

  // If the old state was active, add its duration to the total active time for
  // the task.
  if (IsStateActorControlledAndNotWaiting(old_state)) {
    total_actor_controlled_active_time_ += old_state_duration;
  }

  // Record granular state transition histograms.
  RecordActorTaskStateTransitionDuration(old_state_duration, old_state);
  RecordActorTaskStateTransitionActionCount(actions_in_current_state_,
                                            old_state, new_state);

  if (auto* old_waiting =
          std::get_if<InternalState::WaitingOnUser>(&task_state_)) {
    PostCancelPendingUserRequest(*old_waiting);
  }
  task_state_ = std::move(next_state);
  // Actor and user control states must be mutually exclusive.
  CHECK(IsCompleted() || IsUnderActorControl() != IsUnderUserControl());
  current_state_timer_ = base::ElapsedTimer();
  actions_in_current_state_ = 0;
  // When transitioning into an actor-controlled state, start the timer for
  // visibility metrics and prepare each tab for actuation.
  if (IsStateActorControlled(new_state) && !IsStateActorControlled(old_state)) {
    visibility_timer_ = base::ElapsedTimer();
    for (const auto& [actor_surface_handle, _] : controlled_tabs_) {
      DidTabEnterActorControl(actor_surface_handle);
    }
    // When transitioning out of an actor-controlled state, record the final
    // visibility duration and clean up each tab.
  } else if (!IsStateActorControlled(new_state) &&
             IsStateActorControlled(old_state)) {
    UpdateVisibilityTimes();
    for (const auto& [actor_surface_handle, _] : controlled_tabs_) {
      DidTabExitActorControl(actor_surface_handle);
    }
    ResetToObserveTabsSet();
    ResetAdditionalTabObservations();
  }
  if (IsInterruptedState(new_state)) {
    ++total_number_of_interruptions_;
  }

  // Stopped (and stopping) tasks are tracked separately via
  // `UiEventDispatcher::StopTask`.
  if (!stopped_reason()) {
    ui_event_dispatcher_->OnActorTaskSyncChange(
        ui::UiEventDispatcher::ChangeTaskState{.task_id = id_,
                                               .old_state = old_state,
                                               .new_state = GetUiTaskState()});
  }
  if (flow_logger_ && old_state != new_state) {
    RecordFlowStateTransition(old_state, new_state);
  }

  service_->NotifyTaskStateChanged(*this);

  // If the state is to be finished/cancelled record a histogram.
  if (const auto* completed =
          std::get_if<InternalState::Completed>(&task_state_)) {
    RecordActorTaskVisibilityDurationHistograms(
        total_time_visible_, total_time_not_visible_, completed->reason);
    RecordActorTaskCompletion(
        completed->reason, base::TimeTicks::Now() - create_time_,
        total_actor_controlled_active_time_, total_number_of_interruptions_,
        total_number_of_actions_, glic_initial_invocation_source_);
  }
}

void ActorTask::Act(std::vector<std::unique_ptr<ToolRequest>>&& actions,
                    ActCallback callback) {
  Act(std::move(actions), /*on_actions_accepted=*/base::OnceClosure(),
      std::move(callback));
}

void ActorTask::Act(std::vector<std::unique_ptr<ToolRequest>>&& actions,
                    base::OnceClosure on_actions_accepted,
                    ActCallback callback) {
  if (IsUnderUserControl()) {
    journal_->Log(GURL(), id(), "ActorTask::Act",
                  JournalDetailsBuilder().AddError("Task is paused").Build());
    MaybeRunLater(
        base::BindOnce(std::move(callback),
                       MakeResultVector(mojom::ActionResultCode::kTaskPaused),
                       TabObservationStrategy()));
    return;
  }
  if (IsCompleted()) {
    journal_->Log(GURL(), id(), "ActorTask::Act",
                  JournalDetailsBuilder().AddError("Task is Stopped").Build());
    MaybeRunLater(
        base::BindOnce(std::move(callback),
                       MakeResultVector(mojom::ActionResultCode::kTaskWentAway),
                       TabObservationStrategy()));
    return;
  }

  if (GetState() == State::kWaitingOnUser) {
    journal_->Log(
        GURL(), id(), "ActorTask::Act",
        JournalDetailsBuilder().AddError("Task is Waiting for User").Build());
    MaybeRunLater(base::BindOnce(
        std::move(callback),
        MakeResultVector(mojom::ActionResultCode::kInvalidTaskStateForAct),
        TabObservationStrategy()));
    return;
  }

  ResetToObserveTabsSet();
  ResetAdditionalTabObservations();

  callback_for_act_ = std::move(callback);

  // TODO(b/474410401): ActorTask tabs should be explicitly added by the client.
  ActorSurfaceHandleSet actor_surfaces_to_add;
  for (const std::unique_ptr<ToolRequest>& request : actions) {
    if (request->GetActorSurfaceHandle() != ActorSurfaceHandle::Null()) {
      actor_surfaces_to_add.insert(request->GetActorSurfaceHandle());
    }
  }

  // Resetting `did_add_tabs_callback_` cancels the tab-adding step of an
  // earlier call that hasn't started its actions yet, so that call's
  // `on_actions_accepted` never runs.
  did_add_tabs_callback_.Reset(base::BindOnce(&ActorTask::DidEarlyAddTabs,
                                              GetWeakPtr(), std::move(actions),
                                              std::move(on_actions_accepted)));
  auto add_tabs_barrier = base::BarrierCallback<mojom::ActionResultPtr>(
      actor_surfaces_to_add.size(), did_add_tabs_callback_.callback());
  for (const ActorSurfaceHandle& actor_surface_handle : actor_surfaces_to_add) {
    AddActorSurface(actor_surface_handle, /*stop_task_on_detach=*/true,
                    add_tabs_barrier);
  }
}

void ActorTask::OnFinishedAct(
    std::vector<ToolResultWithLatencyInfo> action_results,
    TabObservationStrategy observation_strategy) {
  on_finished_act_callback_.Cancel();
  mojom::ActionResultPtr result = MakeOkResult();
  for (const auto& action_result : action_results) {
    if (!action_result.tool_result.Ok()) {
      result = action_result.tool_result.deprecated_action_result()->Clone();
      break;
    }
  }

  if (GetState() != State::kActing) {
    // Note: this likely isn't a problem when it happens - e.g. the task was
    // paused while the act was in progress but we note it here for debugging
    // purposes.
    journal_->Log(GURL(), id(), "ActorTask::OnFinishedAct",
                  JournalDetailsBuilder()
                      .Add("result", ToDebugString(*result))
                      .Add("Not in kActing state", base::ToString(GetState()))
                      .Build());
  }

  CHECK(callback_for_act_, base::NotFatalUntil::M165);
  if (callback_for_act_) {
    // A task can finish while still in `kCreated` or `kReflecting` if early tab
    // addition fails before transitioning to `kActing`, or in `kWaitingOnUser`
    // if cancelled while interrupted.
    // TODO(crbug.com/584658141): CHECK-exclusion: Convert to a CHECK once we
    // are confident it won't be triggered.
    DCHECK(GetState() == State::kCreated || GetState() == State::kActing ||
           GetState() == State::kReflecting ||
           GetState() == State::kWaitingOnUser);
    action_tracker_for_metrics_->OnFinishedAct(*result);
    // Remove surfaces before running the callback, which may call `Act()`
    // again. Take the callback first in case removing a surface stops or pauses
    // the task.
    ActCallback callback = std::move(callback_for_act_);
    base::WeakPtr<ActorTask> weak_this = GetWeakPtr();
    ClearTabStateIfNotRetainingTabs();
    if (GetState() == State::kWaitingOnUser) {
      if (flow_logger_) {
        flow_logger_->CancelUserConfirmation();
      }
      Uninterrupt(State::kReflecting);
    }
    std::move(callback).Run(std::move(action_results),
                            std::move(observation_strategy));
    // The callback may have destroyed the task or called Act() again. A new
    // call owns the state from here.
    if (!weak_this || callback_for_act_) {
      return;
    }
  }

  if (GetState() == State::kActing) {
    TransitionTo(InternalState::Reflecting{});
  }
}

void ActorTask::Stop(StoppedReason stop_reason) {
  // Invoke the callback before changing states so that the client sees the Act
  // result before seeing the state transition.
  mojom::ActionResultCode result_code = mojom::ActionResultCode::kTaskWentAway;
  if (stop_reason == StoppedReason::kUserNavigatedAway) {
    result_code = mojom::ActionResultCode::kUserNavigatedAway;
  }

  // Expose `stop_reason` while `callback_for_act_` and
  // `CancelOngoingActions()` run, before entering `InternalState::Completed`.
  base::AutoReset<std::optional<StoppedReason>> stopping(&stopping_reason_,
                                                         stop_reason);

  if (callback_for_act_) {
    // A task can be stopped while still in `kCreated` or `kReflecting` if an
    // Act request is waiting on asynchronous tab addition before transitioning
    // to `kActing`.
    CHECK(GetState() == State::kActing || GetState() == State::kWaitingOnUser ||
              GetState() == State::kCreated || GetState() == State::kReflecting,
          base::NotFatalUntil::M161);
    mojom::ActionResultPtr result = MakeResult(result_code);
    action_tracker_for_metrics_->OnFinishedAct(*result);
    std::move(callback_for_act_)
        .Run(MakeResultVector(std::move(result)), TabObservationStrategy());
  }

  CancelOngoingActions(result_code);

  end_time_ = base::Time::Now();
  State final_state = GetTaskStateFromStoppedReason(stop_reason);
  // Remove all the tabs from the task before entering `Completed`, suppressing
  // surface-change callbacks during teardown.
  ActorSurfaceHandle last_actor_surface_handle;
  while (!controlled_tabs_.empty()) {
    last_actor_surface_handle = controlled_tabs_.begin()->first;
    RemoveActorSurfaceInternal(last_actor_surface_handle,
                               /*notify_surfaces_changed=*/false);
  }

  TransitionTo(InternalState::Completed{.reason = stop_reason});

  ui_event_dispatcher_->OnActorTaskSyncChange(ui::UiEventDispatcher::StopTask{
      .task_id = id_,
      .final_state = final_state,
      .title = title_,
      .last_acted_on_tab_handle = last_actor_surface_handle.GetTabHandle(),
      .duration = duration_,
      .feature_mode = feature_mode_,
      .source_info = source_info_});
}

void ActorTask::Pause(bool from_actor) {
  PauseInternal(from_actor, /*taken_over=*/false);
}

void ActorTask::PauseInternal(bool from_actor, bool taken_over) {
  if (IsCompleted()) {
    return;
  }

  // Suppress re-entrant `Uninterrupt()` while `callback_for_act_` and
  // `CancelOngoingActions()` run, before entering `InternalState::Paused`.
  base::AutoReset<bool> pausing(&is_pausing_, true);

  // Invoke the callback before changing states so that the client sees the Act
  // result before seeing the state transition.
  if (callback_for_act_) {
    // A task can be paused while still in `kCreated` or `kReflecting` if an Act
    // request is waiting on asynchronous tab addition before transitioning to
    // `kActing`.
    CHECK(GetState() == State::kActing || GetState() == State::kWaitingOnUser ||
              GetState() == State::kCreated || GetState() == State::kReflecting,
          base::NotFatalUntil::M161);
    mojom::ActionResultPtr result =
        MakeResult(mojom::ActionResultCode::kTaskPaused);
    action_tracker_for_metrics_->OnFinishedAct(*result);
    std::move(callback_for_act_)
        .Run(MakeResultVector(std::move(result)), TabObservationStrategy());
  }

  CancelOngoingActions(mojom::ActionResultCode::kTaskPaused);
  // `OnFinishedAct()` does not clear tabs for a paused call, since the
  // callback has already run.
  ClearTabStateIfNotRetainingTabs();
  TransitionTo(InternalState::Paused{
      .by_actor = from_actor, .taken_over = taken_over || IsTakenOver()});
}

void ActorTask::Resume() {
  // Only resume from a paused state; interrupts must exit via `Uninterrupt()`.
  if (!IsPaused()) {
    return;
  }

  TransitionTo(InternalState::Reflecting{});
}

void ActorTask::TakeOver(tabs::TabHandle tab_handle) {
  if (IsCompleted()) {
    return;
  }
  if (IsTakenOver()) {
    CHECK(!IsUnderActorControl());
  } else {
    journal_->Log(
        GURL(), id(), "ActorTask::TakeOver",
        JournalDetailsBuilder().Add("state", ToString(GetState())).Build());
    if (IsUnderActorControl()) {
      PauseInternal(/*from_actor=*/false, /*taken_over=*/true);
    } else {
      // The user already has the page, so the state doesn't change. Record the
      // takeover in place and notify the service's observers.
      if (auto* paused = std::get_if<InternalState::Paused>(&task_state_)) {
        paused->taken_over = true;
      } else if (auto* waiting =
                     std::get_if<InternalState::WaitingOnUser>(&task_state_)) {
        CHECK_EQ(waiting->control,
                 InternalState::WaitingOnUser::Control::kUser);
        waiting->control =
            InternalState::WaitingOnUser::Control::kUserTakenOver;
      } else {
        NOTREACHED();
      }
      service_->NotifyTaskStateChanged(*this);
    }
  }
  // Observers above run synchronously and may stop or resume the task; only
  // show takeover UI if the task is still active and taken over.
  if (IsCompleted() || !IsTakenOver()) {
    return;
  }
  if (flow_delegate_) {
    flow_delegate_->OnTaskTakenOver(id_, tab_handle);
  }
}

bool ActorTask::IsTakenOver() const {
  return std::visit(
      absl::Overload{
          [](const InternalState::Created&) { return false; },
          [](const InternalState::Acting&) { return false; },
          [](const InternalState::Reflecting&) { return false; },
          [](const InternalState::Paused& s) { return s.taken_over; },
          [](const InternalState::WaitingOnUser& s) {
            return s.control ==
                   InternalState::WaitingOnUser::Control::kUserTakenOver;
          },
          [](const InternalState::Completed&) { return false; },
      },
      task_state_);
}

void ActorTask::Interrupt(bool retain_user_control,
                          InterruptReason interrupt_reason) {
  if (!IsStateActorControlledAndNotWaiting(GetState())) {
    return;
  }
  execution_engine_->PauseOngoingAct();
  TransitionTo(InternalState::WaitingOnUser{
      .reason = interrupt_reason,
      .control = retain_user_control
                     ? InternalState::WaitingOnUser::Control::kUser
                     : InternalState::WaitingOnUser::Control::kActor});
}

void ActorTask::PostCancelPendingUserRequest(
    InternalState::WaitingOnUser& waiting) {
  auto* pending =
      std::get_if<InternalState::PendingUserRequest>(&waiting.user_request);
  if (!pending || !pending->on_response) {
    return;
  }
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(std::move(pending->on_response), std::nullopt));
}

std::optional<UserRequestId> ActorTask::InterruptWithUserRequest(
    InterruptReason interrupt_reason,
    UserRequest request,
    UserRequestResponseCallback on_response) {
  CHECK(on_response);
  CHECK(request.id.is_null());
  if (stopping_reason_.has_value() || is_pausing_ || !IsUnderActorControl()) {
    return std::nullopt;
  }
  if (!IsAnswerableUserRequest(request)) {
    return std::nullopt;
  }

  const UserRequestId request_id =
      service_->GenerateNextUserRequestId(base::PassKey<ActorTask>());
  request.id = request_id;
  if (auto* waiting = std::get_if<InternalState::WaitingOnUser>(&task_state_)) {
    // Already in `WaitingOnUser` under actor control: update in place rather
    // than calling `TransitionTo()`, matching `TakeOver()` and avoiding a
    // spurious `kWaitingOnUser -> kWaitingOnUser` state transition.
    const bool was_confirmation =
        waiting->reason == InterruptReason::kWaitingUserConfirmation;
    const bool is_confirmation =
        interrupt_reason == InterruptReason::kWaitingUserConfirmation;
    PostCancelPendingUserRequest(*waiting);
    waiting->reason = interrupt_reason;
    waiting->user_request.emplace<InternalState::PendingUserRequest>(
        std::move(request), std::move(on_response));
    if (flow_logger_ && was_confirmation != is_confirmation) {
      if (is_confirmation) {
        flow_logger_->LogUserConfirmationRequired();
      } else {
        flow_logger_->CancelUserConfirmation();
      }
    }
    service_->NotifyTaskStateChanged(*this);
    return request_id;
  }

  execution_engine_->PauseOngoingAct();
  TransitionTo(InternalState::WaitingOnUser{
      .reason = interrupt_reason,
      .control = InternalState::WaitingOnUser::Control::kActor,
      .user_request = InternalState::PendingUserRequest(
          std::move(request), std::move(on_response))});
  return request_id;
}

const UserRequest* ActorTask::GetPendingUserRequest() const {
  const auto* waiting = std::get_if<InternalState::WaitingOnUser>(&task_state_);
  if (!waiting) {
    return nullptr;
  }
  const auto* pending =
      std::get_if<InternalState::PendingUserRequest>(&waiting->user_request);
  return pending ? &pending->request : nullptr;
}

bool ActorTask::IsUserRequestResolved() const {
  const auto* waiting = std::get_if<InternalState::WaitingOnUser>(&task_state_);
  return waiting && std::holds_alternative<InternalState::ResolvedUserRequest>(
                        waiting->user_request);
}

void ActorTask::ClearPendingUserRequest(UserRequestId request_id) {
  auto* waiting = std::get_if<InternalState::WaitingOnUser>(&task_state_);
  if (!waiting) {
    return;
  }
  const auto* pending =
      std::get_if<InternalState::PendingUserRequest>(&waiting->user_request);
  if (!pending || pending->request.id != request_id) {
    return;
  }
  waiting->user_request = InternalState::ResolvedUserRequest{request_id};
  if (stopping_reason_.has_value() || is_pausing_) {
    return;
  }
  service_->NotifyTaskStateChanged(*this);
}

bool ActorTask::AnswerUserRequest(UserResponse response) {
  if (stopping_reason_.has_value() || is_pausing_) {
    return false;
  }
  auto* waiting = std::get_if<InternalState::WaitingOnUser>(&task_state_);
  if (!waiting) {
    return false;
  }
  auto* pending =
      std::get_if<InternalState::PendingUserRequest>(&waiting->user_request);
  if (!pending || !IsValidUserResponse(pending->request, response)) {
    return false;
  }
  const UserRequestId answered_id = pending->request.id;
  UserRequestResponseCallback on_response = std::move(pending->on_response);
  waiting->user_request = InternalState::ResolvedUserRequest{answered_id};

  // Run `on_response` before notifying observers so a callback that
  // synchronously uninterrupts or stops the task transitions cleanly in one
  // notification without flashing a resolved `kWaitingOnUser` intermediate.
  base::WeakPtr<ActorTask> weak_this = GetWeakPtr();
  std::move(on_response).Run(std::move(response));
  if (!weak_this) {
    return true;
  }
  if (const auto* still_waiting =
          std::get_if<InternalState::WaitingOnUser>(&task_state_)) {
    if (const auto* resolved = std::get_if<InternalState::ResolvedUserRequest>(
            &still_waiting->user_request);
        resolved && resolved->request_id == answered_id) {
      service_->NotifyTaskStateChanged(*this);
    }
  }
  return true;
}

void ActorTask::Uninterrupt(std::optional<State> new_state) {
  if (stopping_reason_.has_value() || is_pausing_) {
    return;
  }
  const auto* waiting = std::get_if<InternalState::WaitingOnUser>(&task_state_);
  if (!waiting) {
    return;
  }
  const State next_state = new_state.value_or(
      execution_engine_->IsExecutingActCall() ? State::kActing
                                              : State::kReflecting);
  const bool was_under_user_control =
      waiting->control != InternalState::WaitingOnUser::Control::kActor;
  SetState(next_state);
  if (was_under_user_control && IsUnderActorControl()) {
    for (const auto& [actor_surface_handle, controlled_state] :
         controlled_tabs_) {
      content::WebContents* contents = controlled_state->web_contents();
      if (!contents) {
        // If the user navigated while interrupted with user control,
        // PrimaryPageChanged() detached `controlled_state` from its
        // WebContents. Resolve the current contents from the surface handle so
        // `controlled_state` can be re-attached and the post-navigation
        // history entry recorded.
        contents = GetWebContentsIfSurfaceAlive(actor_surface_handle.Get());
      }
      if (contents) {
        // Re-attach if the user's navigation detached `controlled_state`.
        if (!controlled_state->web_contents()) {
          DidContentsEnterActorControl(controlled_state.get(), contents);
        }
        // The user may have navigated while in control.
        RecordHistoryEntryReachedByTask(actor_surface_handle, *contents);
      }
    }
  }
  execution_engine_->DidUninterruptTask();
}

bool ActorTask::CancelOngoingActions(mojom::ActionResultCode reason) {
  if (IsCompleted()) {
    return false;
  }

  did_add_tabs_callback_.Cancel();

  if (!callback_for_act_) {
    // Stop() and Pause() already consumed `callback_for_act_` synchronously.
    // Cancel `on_finished_act_callback_` so the posted OnFinishedAct() from
    // CancelOngoingAct() cannot clobber a subsequent Act() (e.g. after Resume).
    on_finished_act_callback_.Cancel();
    execution_engine_->CancelOngoingAct(reason);
  } else if (!on_finished_act_callback_.IsCancelled()) {
    // ExecutionEngine::Act() is in flight and will post OnFinishedAct().
    execution_engine_->CancelOngoingAct(reason);
  } else {
    // Still in early tab-add (`did_add_tabs_callback_`); ExecutionEngine::Act()
    // has not been called, so post OnFinishedAct() directly so all Act()
    // finalization runs through OnFinishedAct().
    on_finished_act_callback_.Reset(base::BindOnce(
        &ActorTask::OnFinishedAct, weak_ptr_factory_.GetWeakPtr()));
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(on_finished_act_callback_.callback(),
                                  MakeResultVector(MakeResult(reason)),
                                  TabObservationStrategy()));
  }

  switch (reason) {
    case mojom::ActionResultCode::kTaskWentAway:
    case mojom::ActionResultCode::kActionsCancelled:
    case mojom::ActionResultCode::kUserNavigatedAway:
      execution_engine_->RunUserTakeoverCallbackIfExists(
          /*should_cancel=*/true);
      break;
    case mojom::ActionResultCode::kTaskPaused:
      execution_engine_->RunUserTakeoverCallbackIfExists(
          /*should_cancel=*/false);
      break;
    default:
      NOTREACHED();
  }

  return true;
}

void ActorTask::OnUserNavigatedAwayFromSurface(
    ActorSurfaceHandle actor_surface_handle) {
  if (IsCompleted() || !HasActorSurface(actor_surface_handle)) {
    return;
  }

  CancelOngoingActions(mojom::ActionResultCode::kUserNavigatedAway);
  RemoveActorSurface(actor_surface_handle);
}

bool ActorTask::IsPaused() const {
  return std::holds_alternative<InternalState::Paused>(task_state_);
}

bool ActorTask::IsUnderUserControl() const {
  return std::visit(absl::Overload{
                        [](const InternalState::Created&) { return false; },
                        [](const InternalState::Acting&) { return false; },
                        [](const InternalState::Reflecting&) { return false; },
                        [](const InternalState::Paused&) { return true; },
                        [](const InternalState::WaitingOnUser& s) {
                          return s.control !=
                                 InternalState::WaitingOnUser::Control::kActor;
                        },
                        [](const InternalState::Completed&) { return false; },
                    },
                    task_state_);
}

bool ActorTask::IsUnderActorControl() const {
  return std::visit(absl::Overload{
                        [](const InternalState::Created&) { return true; },
                        [](const InternalState::Acting&) { return true; },
                        [](const InternalState::Reflecting&) { return true; },
                        [](const InternalState::Paused&) { return false; },
                        [](const InternalState::WaitingOnUser& s) {
                          return s.control ==
                                 InternalState::WaitingOnUser::Control::kActor;
                        },
                        [](const InternalState::Completed&) { return false; },
                    },
                    task_state_);
}

bool ActorTask::IsCompleted() const {
  return std::holds_alternative<InternalState::Completed>(task_state_);
}

// static
bool ActorTask::IsCompletedState(State state) {
  return (state == State::kFinished) || (state == State::kCancelled) ||
         (state == State::kFailed);
}

base::Time ActorTask::GetEndTime() const {
  return end_time_;
}

void ActorTask::AddActorSurface(ActorSurfaceHandle actor_surface_handle,
                                bool stop_task_on_detach,
                                AddTabCallback callback) {
  if (!IsUnderActorControl()) {
    journal_->Log(
        GURL(), id(), "ActorTask::AddTab",
        JournalDetailsBuilder().AddError("Not Under Actor Control").Build());
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(
            std::move(callback),
            MakeResult(IsUnderUserControl()
                           ? mojom::ActionResultCode::kTaskPaused
                           : mojom::ActionResultCode::kTaskWentAway)));
    return;
  }
  ActorSurface* actor_surface = actor_surface_handle.Get();
  if (CheckCrossProfileAndLog(actor_surface, actor_surface_handle,
                              "ActorTask::AddTab")) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(
            std::move(callback),
            MakeResult(actor_surface
                           ? mojom::ActionResultCode::kActionTargetCrossProfile
                           : mojom::ActionResultCode::kTabWentAway)));
    return;
  }

  if (controlled_tabs_.contains(actor_surface_handle)) {
    const bool changed = last_actuated_tab_ != actor_surface_handle;
    last_actuated_tab_ = actor_surface_handle;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(callback), MakeOkResult()));
    if (changed) {
      service_->NotifyTaskSurfacesChanged(*this);
    }
    return;
  }

  const tabs::TabHandle tab_handle = actor_surface_handle.GetTabHandle();
  if (const ActorTask* controlling_task =
          service_->GetTaskFromActorSurface(actor_surface_handle)) {
    journal_->Log(GURL(), id(), "ActorTask::AddTab",
                  JournalDetailsBuilder()
                      .Add("tab_id", tab_handle.raw_value())
                      .Add("existing_task_id", controlling_task->id().value())
                      .AddError("Tab already controlled by another task")
                      .Build());
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(
            std::move(callback),
            MakeResult(mojom::ActionResultCode::kTabOwnedByAnotherTask,
                       /*requires_page_stabilization=*/false,
                       "The tab is already controlled by another task.")));
    return;
  }

  if (actor_surface->IsTab() && delegate_) {
    const mojom::ActionResultCode code =
        delegate_->CanAddTabToTask(id_, tab_handle);
    if (code != mojom::ActionResultCode::kOk) {
      journal_->Log(GURL(), id(), "ActorTask::AddTab",
                    JournalDetailsBuilder()
                        .Add("tab_id", tab_handle.raw_value())
                        .Add("result_code", base::ToString(code))
                        .AddError("Tab rejected by task delegate")
                        .Build());
      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE,
          base::BindOnce(std::move(callback),
                         MakeResult(code, /*requires_page_stabilization=*/false,
                                    "The tab cannot be added to this task.")));
      return;
    }
  }

  journal_->Log(
      GURL(), id(), "ActorTask::AddTab",
      JournalDetailsBuilder()
          .AddActorSurface(actor_surface_handle.raw_value(),
                           actor_surface_handle.GetTabHandle().raw_value())
          .Build());

  controlled_tabs_.emplace(
      actor_surface_handle,
      std::make_unique<ActorControlledTabState>(this, actor_surface_handle,
                                                stop_task_on_detach));
  last_actuated_tab_ = actor_surface_handle;

  StopPendingMainFrameNavigation(actor_surface->GetWebContents());
  DidTabEnterActorControl(actor_surface_handle);

  // TODO(b/567721071): UI actually cares about visible tabs - determine how UI
  // events should be sent when in headless.
  if (actor_surface->IsTab()) {
    NotifyUiOfAddedTab(actor_surface_handle, tab_handle, std::move(callback));
  } else {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(callback), MakeOkResult()));
  }

  // Post-task this delegate call to avoid any performance issues. Skip for
  // headless surfaces; `OnActorSurfacePromoted()` notifies once it becomes a
  // tab.
  if (delegate_ && actor_surface->IsTab()) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&ActorTaskDelegate::OnTabAddedToTask,
                                  delegate_, id_, tab_handle));
  }
  service_->NotifyTaskSurfacesChanged(*this);
}

ActorTask::State ActorTask::GetUiTaskState() const {
  // TODO(crbug.com/596037578): Remove this UI state rewrite once
  // `UiEventDispatcher` distinguishes user-controlled interrupts directly.
  if (const auto* waiting =
          std::get_if<InternalState::WaitingOnUser>(&task_state_);
      waiting &&
      waiting->control != InternalState::WaitingOnUser::Control::kActor) {
    return State::kPausedByActor;
  }
  return GetState();
}

void ActorTask::OnActorSurfacePromoted(
    ActorSurfaceHandle actor_surface_handle) {
  ActorControlledTabState* state =
      base::FindPtrOrNull(controlled_tabs_, actor_surface_handle);
  if (!state) {
    return;
  }
  ActorSurface* actor_surface = actor_surface_handle.Get();
  CHECK(actor_surface && actor_surface->IsTab());
  tabs::TabInterface* tab = actor_surface->GetTabHandle()->Get();
  CHECK(tab);
  const tabs::TabHandle tab_handle = tab->GetHandle();
  journal_->Log(
      GURL(), id(), "ActorTask::OnActorSurfacePromoted",
      JournalDetailsBuilder()
          .AddActorSurface(actor_surface_handle.raw_value(),
                           actor_surface_handle.GetTabHandle().raw_value())
          .Build());

  // Discards are observed for as long as the surface is in the task.
  ObserveTabDiscard(*state, *tab);
  if (IsStateActorControlledAndNotWaiting(GetState())) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&ActorTask::NotifyUiOfPromotedTab,
                                  weak_ptr_factory_.GetWeakPtr(), tab_handle));
  } else if (!IsCompleted()) {
    // When the task is paused or waiting on user, avoid dispatching `AddTab`
    // (which activates the actor overlay/scrim) and instead sync the current
    // task state to the newly promoted tab.
    const State ui_task_state = GetUiTaskState();
    ui_event_dispatcher_->OnActorTaskSyncChange(
        ui::UiEventDispatcher::ChangeTaskState{.task_id = id_,
                                               .old_state = ui_task_state,
                                               .new_state = ui_task_state});
  }
  if (!IsCompleted() && flow_delegate_) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&ActorTask::NotifyFlowDelegateOfAddedTab,
                                  weak_ptr_factory_.GetWeakPtr(), tab_handle));
  }
  // `AddActorSurface()` skips `OnTabAddedToTask()` while the surface is
  // headless; notify now with the real tab.
  if (delegate_) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&ActorTaskDelegate::OnTabAddedToTask,
                                  delegate_, id_, tab_handle));
  }
  if (IsStateActorControlled(GetState())) {
    UpdateVisibilityTimes();
  }
  RecomputeHasVisibleTab();
  service_->NotifyTaskSurfacesChanged(*this);
}

void ActorTask::NotifyUiOfAddedTab(ActorSurfaceHandle actor_surface_handle,
                                   tabs::TabHandle tab_handle,
                                   AddTabCallback callback) {
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&ActorTask::DispatchUiAddTab,
                     weak_ptr_factory_.GetWeakPtr(), actor_surface_handle,
                     tab_handle, std::move(callback)));
  if (flow_delegate_) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&ActorTask::NotifyFlowDelegateOfAddedTab,
                                  weak_ptr_factory_.GetWeakPtr(), tab_handle));
  }
}

void ActorTask::DispatchUiAddTab(ActorSurfaceHandle actor_surface_handle,
                                 tabs::TabHandle tab_handle,
                                 AddTabCallback callback) {
  if (IsCompleted()) {
    std::move(callback).Run(MakeResult(mojom::ActionResultCode::kTaskWentAway));
    return;
  }
  if (!HasActorSurface(actor_surface_handle)) {
    std::move(callback).Run(MakeResult(mojom::ActionResultCode::kTabWentAway));
    return;
  }
  ui_event_dispatcher_->OnActorTaskAsyncChange(
      ui::UiEventDispatcher::AddTab{.task_id = id_, .handle = tab_handle},
      std::move(callback));
}

void ActorTask::NotifyUiOfPromotedTab(tabs::TabHandle tab_handle) {
  if (!IsStateActorControlledAndNotWaiting(GetState()) || !tab_handle.Get()) {
    return;
  }
  ActorSurfaceHandle actor_surface_handle =
      ActorSurfaceHandle::From(tab_handle);
  ActorSurface* actor_surface = actor_surface_handle.Get();
  if (!actor_surface || !actor_surface->IsTab() ||
      !HasActorSurface(actor_surface_handle)) {
    return;
  }
  ui_event_dispatcher_->OnActorTaskAsyncChange(
      ui::UiEventDispatcher::AddTab{.task_id = id_, .handle = tab_handle},
      base::DoNothing());
}

void ActorTask::NotifyFlowDelegateOfAddedTab(tabs::TabHandle tab_handle) {
  if (!flow_delegate_ || IsCompleted() || !tab_handle.Get()) {
    return;
  }
  ActorSurfaceHandle actor_surface_handle =
      ActorSurfaceHandle::From(tab_handle);
  ActorSurface* actor_surface = actor_surface_handle.Get();
  if (!actor_surface || !actor_surface->IsTab() ||
      !HasActorSurface(actor_surface_handle)) {
    return;
  }
  flow_delegate_->OnTabAddedToTask(id_, tab_handle);
}

// TODO(crbug.com/450524344): Add a test for this. Note that at this point the
// tab is not yet associated with the new_contents.
void ActorTask::HandleDiscardContents(tabs::TabInterface* tab,
                                      content::WebContents* old_contents,
                                      content::WebContents* new_contents) {
  const ActorSurfaceHandle actor_surface_handle =
      ActorSurfaceHandle::From(tab->GetHandle());
  CHECK(controlled_tabs_.contains(actor_surface_handle));
  // Also called while the user controls the task, e.g. when paused.
  RemapHistoryEntriesReachedByTask(actor_surface_handle, *old_contents,
                                   *new_contents);
  ActorControlledTabState* state = controlled_tabs_[actor_surface_handle].get();
  state->last_non_error_origin_observer.ObservePreservingOrigin(new_contents);
  if (IsUnderActorControl()) {
    RecordHistoryEntryReachedByTask(actor_surface_handle, *new_contents);
    DidContentsEnterActorControl(state, new_contents);
  }
}

void ActorTask::RemoveActorSurface(ActorSurfaceHandle actor_surface_handle) {
  RemoveActorSurfaceInternal(actor_surface_handle,
                             /*notify_surfaces_changed=*/true);
}

void ActorTask::RemoveActorSurfaceInternal(
    ActorSurfaceHandle actor_surface_handle,
    bool notify_surfaces_changed) {
  if (IsActingOnActorSurface(actor_surface_handle)) {
    // Record the tab visibility duration.
    UpdateVisibilityTimes();
    DidTabExitActorControl(actor_surface_handle);
  } else if (auto it = controlled_tabs_.find(actor_surface_handle);
             it != controlled_tabs_.end() &&
             IsStateActorControlled(GetState())) {
    // When interrupted with user control, the task is still in
    // `kWaitingOnUser` (so `DidTabExitActorControl()` did not run on
    // `Interrupt()`), while `IsActingOnActorSurface()` is false. Ensure any
    // attached interceptor UserData is removed before dropping the surface
    // from `controlled_tabs_`.
    content::WebContents* contents = it->second->web_contents();
    if (!contents) {
      contents = GetWebContentsIfSurfaceAlive(actor_surface_handle.Get());
    }
    if (contents) {
      MaybeRemoveJavaScriptDialogInterceptor(actor_surface_handle, *contents);
    }
  }
  auto num_removed = controlled_tabs_.erase(actor_surface_handle);
  RecomputeHasVisibleTab();

  if (num_removed > 0) {
    const tabs::TabHandle tab_handle = actor_surface_handle.GetTabHandle();
    journal_->Log(
        GURL(), id(), "ActorTask::RemoveTab",
        JournalDetailsBuilder()
            .AddActorSurface(actor_surface_handle.raw_value(),
                             actor_surface_handle.GetTabHandle().raw_value())
            .Build());

    // Notify the UI of the tab removal.
    // We call this synchronously since a Stop will destroy the ActorTask
    // in the same event pump and the UIEventDispatcher will be destroyed
    // before dispatching the event.
    ui_event_dispatcher_->OnActorTaskSyncChange(
        ui::UiEventDispatcher::RemoveTab{.task_id = id_, .handle = tab_handle});
    if (notify_surfaces_changed && !IsCompleted()) {
      service_->NotifyTaskSurfacesChanged(*this);
    }
  }
}

void ActorTask::ObserveActorSurfaceOnce(
    ActorSurfaceHandle actor_surface_handle) {
  CHECK(IsUnderActorControl());

  if (to_observe_tabs_.contains(actor_surface_handle) ||
      controlled_tabs_.contains(actor_surface_handle)) {
    return;
  }

  ActorSurface* actor_surface = actor_surface_handle.Get();
  if (CheckCrossProfileAndLog(actor_surface, actor_surface_handle,
                              "ObserveTabOnce")) {
    return;
  }

  journal_->Log(
      GURL(), id(), "ObserveTabOnce",
      JournalDetailsBuilder()
          .AddActorSurface(actor_surface_handle.raw_value(),
                           actor_surface_handle.GetTabHandle().raw_value())
          .Build());

  auto itr = to_observe_tabs_
                 .emplace(actor_surface_handle,
                          std::make_unique<ActorControlledTabState>(
                              this, actor_surface_handle,
                              /*stop_task_on_detach=*/true))
                 .first;
  ActorControlledTabState* state = itr->second.get();

  content::WebContents* contents = actor_surface->GetWebContents();
  StopPendingMainFrameNavigation(contents);
  DidContentsEnterActorControl(state, contents);
}

void ActorTask::OnActorSurfaceWillDetach(
    ActorSurfaceHandle actor_surface_handle) {
  to_observe_tabs_.erase(actor_surface_handle);

  // If the removed tab is only being observed, we can just remove it without
  // disrupting the task. If the task hasn't gotten the observation it wanted
  // for this tab, then won't be able to get it and will need to do something
  // else.
  const auto* controlled_tab_state =
      base::FindPtrOrNull(controlled_tabs_, actor_surface_handle);
  if (!controlled_tab_state) {
    return;
  }
  if (!controlled_tab_state->stop_task_on_detach) {
    RemoveActorSurface(actor_surface_handle);
    return;
  }

  // TODO(mcnee): This will also stop a task that's paused. Should we leave
  // paused tasks as is?

  journal_->Log(
      GURL(), id(), "Acting Tab Deleted",
      JournalDetailsBuilder()
          .AddActorSurface(actor_surface_handle.raw_value(),
                           actor_surface_handle.GetTabHandle().raw_value())
          .Build());

  service_->StopTask(id(), StoppedReason::kTabDetached);
}

void ActorTask::DidEarlyAddTabs(
    std::vector<std::unique_ptr<ToolRequest>>&& actions,
    base::OnceClosure on_actions_accepted,
    std::vector<mojom::ActionResultPtr> add_tab_results) {
  // If any tabs failed to be added, return the first failing result and respond
  // with failure.
  for (mojom::ActionResultPtr& result : add_tab_results) {
    if (!IsOk(*result)) {
      OnFinishedAct(MakeResultVector(std::move(result)),
                    TabObservationStrategy());
      return;
    }
  }

  TransitionTo(InternalState::Acting{});

  actions_in_current_state_ += actions.size();
  total_number_of_actions_ += actions.size();

  action_tracker_for_metrics_->WillAct(actions);

  on_finished_act_callback_.Reset(base::BindOnce(
      &ActorTask::OnFinishedAct, weak_ptr_factory_.GetWeakPtr()));
  execution_engine_->Act(std::move(actions), std::move(on_actions_accepted),
                         on_finished_act_callback_.callback());
}

void ActorTask::UpdateVisibilityTimes() {
  if (has_visible_tab_) {
    total_time_visible_ += visibility_timer_.Elapsed();
  } else {
    total_time_not_visible_ += visibility_timer_.Elapsed();
  }
  visibility_timer_ = base::ElapsedTimer();
}

void ActorTask::RecomputeHasVisibleTab() {
  // TODO(crbug.com/540512932): Track full window minimization and complete
  // window occlusion in addition to WebContents visibility.
  bool has_any_visible_tab = false;
  for (const auto& [handle, controlled_state] : controlled_tabs_) {
    // We don't want to show a surface without a tab to the user.
    if (ActorSurface* actor_surface = handle.Get();
        actor_surface && !actor_surface->IsTab()) {
      continue;
    }
    if (controlled_state->web_contents() &&
        controlled_state->web_contents()->GetVisibility() ==
            content::Visibility::VISIBLE) {
      has_any_visible_tab = true;
      break;
    }
  }

  if (has_visible_tab_ == has_any_visible_tab) {
    return;
  }
  has_visible_tab_ = has_any_visible_tab;
  if (delegate_) {
    delegate_->OnTaskTabsVisibilityChanged(id_, has_visible_tab_);
  }
  service_->NotifyTaskVisibilityChanged(*this);
}

void ActorTask::ClearTabStateIfNotRetainingTabs() {
  if (is_exclusive_) {
    return;
  }
  while (!controlled_tabs_.empty()) {
    RemoveActorSurface(controlled_tabs_.begin()->first);
  }
  ResetToObserveTabsSet();
  ResetAdditionalTabObservations();
}

void ActorTask::ResetToObserveTabsSet() {
  for (const auto& [handle, state] : to_observe_tabs_) {
    // The surface may already be gone, so use the page `state` observes.
    if (content::WebContents* contents = state->web_contents()) {
      DidContentsExitActorControl(state.get(), contents);
    }
  }
  to_observe_tabs_.clear();
}

void ActorTask::ResetAdditionalTabObservations() {
  additional_tab_observations_.clear();
}

bool ActorTask::HasActorSurface(ActorSurfaceHandle actor_surface_handle) const {
  return controlled_tabs_.contains(actor_surface_handle);
}

bool ActorTask::IsTrackingActorSurface(
    ActorSurfaceHandle actor_surface_handle) const {
  return controlled_tabs_.contains(actor_surface_handle) ||
         to_observe_tabs_.contains(actor_surface_handle);
}

bool ActorTask::IsActingOnActorSurface(
    ActorSurfaceHandle actor_surface_handle) const {
  if (!IsUnderActorControl()) {
    return false;
  }

  return HasActorSurface(actor_surface_handle);
}

bool ActorTask::IsHistoryEntryReachedByTask(
    ActorSurfaceHandle actor_surface_handle,
    const content::NavigationEntry& entry) const {
  const auto* entries =
      base::FindOrNull(history_entries_reached_by_task_, actor_surface_handle);
  if (!entries) {
    return false;
  }
  // The URL must also match: replaceState() and location.replace() change an
  // entry's URL without changing its ID.
  const GURL* url = base::FindOrNull(*entries, entry.GetUniqueID());
  return url && *url == entry.GetURL();
}

size_t ActorTask::GetHistoryEntriesReachedCountForTesting(
    ActorSurfaceHandle actor_surface_handle) const {
  const auto* entries =
      base::FindOrNull(history_entries_reached_by_task_, actor_surface_handle);
  return entries ? entries->size() : 0;
}

void ActorTask::RecordHistoryEntryReachedByTask(
    ActorSurfaceHandle actor_surface_handle,
    content::WebContents& contents) {
  content::NavigationController& controller = contents.GetController();
  const int index = controller.GetLastCommittedEntryIndex();
  if (index < 0) {
    return;
  }
  const content::NavigationEntry* entry = controller.GetEntryAtIndex(index);
  auto& entries = history_entries_reached_by_task_[actor_surface_handle];
  entries.insert_or_assign(entry->GetUniqueID(), entry->GetURL());

  // NavigationController caps session history and drops pruned forward entries.
  // Bound our map to entries still present in the controller.
  const int entry_count = controller.GetEntryCount();
  if (entries.size() > static_cast<size_t>(entry_count)) {
    absl::flat_hash_set<int> live_ids;
    live_ids.reserve(entry_count);
    for (int i = 0; i < entry_count; ++i) {
      live_ids.insert(controller.GetEntryAtIndex(i)->GetUniqueID());
    }
    absl::erase_if(entries, [&](const auto& pair) {
      return !live_ids.contains(pair.first);
    });
  }
}

void ActorTask::RemapHistoryEntriesReachedByTask(
    ActorSurfaceHandle actor_surface_handle,
    content::WebContents& old_contents,
    content::WebContents& new_contents) {
  auto it = history_entries_reached_by_task_.find(actor_surface_handle);
  if (it == history_entries_reached_by_task_.end()) {
    return;
  }
  // Discarding clones each entry with a new ID, at the same index.
  content::NavigationController& old_controller = old_contents.GetController();
  content::NavigationController& new_controller = new_contents.GetController();
  absl::flat_hash_map<int, GURL> remapped;
  if (old_controller.GetEntryCount() == new_controller.GetEntryCount()) {
    for (int i = 0; i < old_controller.GetEntryCount(); ++i) {
      const content::NavigationEntry* old_entry =
          old_controller.GetEntryAtIndex(i);
      const content::NavigationEntry* new_entry =
          new_controller.GetEntryAtIndex(i);
      if (IsHistoryEntryReachedByTask(actor_surface_handle, *old_entry) &&
          new_entry->GetURL() == old_entry->GetURL()) {
        remapped.insert_or_assign(new_entry->GetUniqueID(),
                                  new_entry->GetURL());
      }
    }
  }
  it->second = std::move(remapped);
}

void ActorTask::OnNavigationFinishedOnSurface(
    ActorSurfaceHandle actor_surface_handle,
    content::NavigationHandle& handle) {
  // Includes page-initiated traversals and reloads. Observe-only surfaces and
  // navigations under user control don't count.
  if (!handle.HasCommitted() || !IsActingOnActorSurface(actor_surface_handle)) {
    return;
  }
  RecordHistoryEntryReachedByTask(actor_surface_handle,
                                  *handle.GetWebContents());
}

ActorTask::ActorSurfaceHandleSet ActorTask::GetActorSurfaces() const {
  ActorSurfaceHandleSet actor_surface_handles;
  for (const auto& [actor_surface_handle, _] : controlled_tabs_) {
    actor_surface_handles.insert(actor_surface_handle);
  }
  return actor_surface_handles;
}

ActorTask::ActorSurfaceHandleSet ActorTask::GetLastActedActorSurfaces() const {
  // TODO(crbug.com/420669167): Currently the client only acts on a single tab
  // so we can return the full set but with multi-tab this will need to be
  // smarter about which tabs are relevant to the last/current action.
  ActorSurfaceHandleSet actor_surface_handles = GetActorSurfaces();
  for (const auto& [actor_surface_handle, _] : to_observe_tabs_) {
    // Re-check observation eligibility at capture time in case the surface lost
    // sharing/focus eligibility while an action (e.g. WaitAction) was running.
    if (!delegate_ ||
        delegate_->CanObserveActorSurface(id_, actor_surface_handle)) {
      actor_surface_handles.insert(actor_surface_handle);
    }
  }
  return actor_surface_handles;
}

ActorSurfaceHandle ActorTask::GetLastActuatedActorSurface() const {
  return last_actuated_tab_;
}

url::Origin ActorTask::GetLastCommittedNonErrorOrigin(
    const content::WebContents* web_contents) const {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  if (!web_contents) {
    return url::Origin();
  }
  for (const auto& [_, state] : controlled_tabs_) {
    if (state->last_non_error_origin_observer.web_contents() == web_contents) {
      return state->last_non_error_origin_observer.last_non_error_origin();
    }
  }
  for (const auto& [_, state] : to_observe_tabs_) {
    if (state->last_non_error_origin_observer.web_contents() == web_contents) {
      return state->last_non_error_origin_observer.last_non_error_origin();
    }
  }
  return url::Origin();
}

void ActorTask::DidTabEnterActorControl(
    ActorSurfaceHandle actor_surface_handle) {
  CHECK(IsActingOnActorSurface(actor_surface_handle),
        base::NotFatalUntil::M161);
  tabs::TabInterface* tab = nullptr;
  content::WebContents* contents = nullptr;
  if (ActorSurface* actor_surface = actor_surface_handle.Get()) {
    std::optional<tabs::TabHandle> surface_tab = actor_surface->GetTabHandle();
    tab = surface_tab ? surface_tab->Get() : nullptr;
    // TODO(b/454107412): This is assuming the tab isn't discarded but nothing
    // guarantees that.
    contents = actor_surface->GetWebContents();
  }
  if (!contents) {
    // Missing contents happens in unittests.
    return;
  }
  ActorControlledTabState* state = controlled_tabs_[actor_surface_handle].get();

  // The current entry is shared whenever the actor takes control.
  RecordHistoryEntryReachedByTask(actor_surface_handle, *contents);

  // Only tabs discard their contents.
  if (tab) {
    ObserveTabDiscard(*state, *tab);
  }
  DidContentsEnterActorControl(state, contents);

  RecomputeHasVisibleTab();
}

void ActorTask::ObserveTabDiscard(ActorControlledTabState& state,
                                  tabs::TabInterface& tab) {
  // TODO(crbug.com/450524344): Add a test for discarded content.
  state.content_discarded_subscription =
      tab.RegisterWillDiscardContents(base::BindRepeating(
          &ActorTask::HandleDiscardContents, weak_ptr_factory_.GetWeakPtr()));
}

void ActorTask::DidContentsEnterActorControl(
    ActorTask::ActorControlledTabState* state,
    content::WebContents* contents) {
  SetFocusState(contents, true);
  if (state->last_non_error_origin_observer.web_contents() != contents) {
    state->last_non_error_origin_observer.StartObserving(contents);
  }
  state->SetContents(contents);
  state->actuation_runner =
      contents->IncrementCapturerCount(gfx::Size(),
                                       /*stay_hidden=*/false,
                                       /*stay_awake=*/true,
                                       /*is_activity=*/true);
  // Notify the tracker that the tab is getting actuated on to influence the
  // prioritization of the renderer process. This will prevent the priority of
  // the tab from dropping to BestEffort when it's not visible. When it is
  // visible, the tab's priority is already boosted.
  glic::GlicPerfTraitsTracker::GetInstance()->NotifyActuationStateChanged(
      contents, glic::GlicActuationState::kActuatingOnBackgroundTab);
#if BUILDFLAG(IS_MAC) && BUILDFLAG(USE_EXTERNAL_POPUP_MENU)
  if (base::FeatureList::IsEnabled(features::kGlicActorInternalPopups)) {
    state->reenable_external_popups = contents->ForbidExternalPopupMenus();
  }
#endif  // BUILDFLAG(IS_MAC) && BUILDFLAG(USE_EXTERNAL_POPUP_MENU)
}

void ActorTask::DidTabExitActorControl(
    ActorSurfaceHandle actor_surface_handle) {
  // Note that the task may still be in an actor-controlled state if we are
  // just removing this tab (e.g. close the tab).
  CHECK(controlled_tabs_.contains(actor_surface_handle),
        base::NotFatalUntil::M161);
  ActorControlledTabState* state = controlled_tabs_[actor_surface_handle].get();
  // The surface may already be gone (e.g. the tab is closing), so use the page
  // the state observes. It follows the tab's contents across discards.
  content::WebContents* contents = state->web_contents();
  if (!contents) {
    // If `state` stopped observing its WebContents during an interruption with
    // user control and was later reused after Uninterrupt(), still detach any
    // interceptor attached to the surface's current WebContents.
    if (content::WebContents* surface_contents =
            GetWebContentsIfSurfaceAlive(actor_surface_handle.Get())) {
      MaybeRemoveJavaScriptDialogInterceptor(actor_surface_handle,
                                             *surface_contents);
    }
    return;
  }

  // Reset focus and remove observers. The discard subscription stays, so that
  // shared history entries are remapped if the tab is discarded while paused.
  MaybeRemoveJavaScriptDialogInterceptor(actor_surface_handle, *contents);
  SetFocusState(contents, std::nullopt);
  state->SetContents(nullptr);
  DidContentsExitActorControl(state, contents);
}

void ActorTask::MaybeRemoveJavaScriptDialogInterceptor(
    ActorSurfaceHandle actor_surface_handle,
    content::WebContents& contents) {
  for (const auto& [task_id, actor_task] : service_->GetActiveTasks()) {
    if (actor_task != this &&
        actor_task->IsActingOnActorSurface(actor_surface_handle)) {
      return;
    }
  }
  JavaScriptDialogInterceptor::RemoveForWebContents(contents);
}

void ActorTask::DidContentsExitActorControl(
    ActorTask::ActorControlledTabState* state,
    content::WebContents* contents) {
  glic::GlicPerfTraitsTracker::GetInstance()->NotifyActuationStateChanged(
      contents, glic::GlicActuationState::kNone);
  SetFocusState(contents, std::nullopt);
  state->SetContents(nullptr);
  // Triggers the ScopedClosureRunner's destructor (via std::optional's
  // destructor), which automatically calls DecrementCapturerCount on the
  // WebContents.
  state->actuation_runner = {};
#if BUILDFLAG(IS_MAC) && BUILDFLAG(USE_EXTERNAL_POPUP_MENU)
  state->reenable_external_popups = {};
#endif  // BUILDFLAG(IS_MAC) && BUILDFLAG(USE_EXTERNAL_POPUP_MENU)
}

bool ActorTask::CheckCrossProfileAndLog(ActorSurface* actor_surface,
                                        ActorSurfaceHandle actor_surface_handle,
                                        std::string_view method_name) {
  if (!actor_surface ||
      !actor_keyed_service().GetSurfaceRegistry().Get(actor_surface_handle)) {
    journal_->Log(
        GURL(), id(), method_name,
        JournalDetailsBuilder()
            .AddActorSurface(actor_surface_handle.raw_value(),
                             actor_surface_handle.GetTabHandle().raw_value())
            .AddError(!actor_surface ? "Tab does not exist"
                                     : "Cross-profile access denied")
            .Build());
    return true;
  }
  return false;
}

void ActorTask::AddAdditionalTabObservations(
    std::vector<optimization_guide::proto::TabObservation> tab_observations) {
  // This is currently only used by the load and extract content tool.
  CHECK(base::FeatureList::IsEnabled(kGlicActorLoadAndExtractContentTool));
  CHECK(additional_tab_observations_.empty());

  additional_tab_observations_ = std::move(tab_observations);
}

std::string ToString(const ActorTask::State& state) {
  using enum ActorTask::State;
  switch (state) {
    case kCreated:
      return "Created";
    case kActing:
      return "Acting";
    case kReflecting:
      return "Reflecting";
    case kPausedByActor:
      return "PausedByActor";
    case kPausedByUser:
      return "PausedByUser";
    case kCancelled:
      return "Cancelled";
    case kFinished:
      return "Finished";
    case kWaitingOnUser:
      return "WaitingOnUser";
    case kFailed:
      return "Failed";
  }
}

std::ostream& operator<<(std::ostream& os, const ActorTask::State& state) {
  return os << ToString(state);
}

void ActorTask::SetStepProgress(std::string step_progress) {
  const bool changed = step_progress_ != step_progress;
  step_progress_ = std::move(step_progress);
  // The UI gets every update, even a repeat, because the cursor chip
  // clears after each action and the next one may reuse the same text.
  // Observers get changes only.
  ui_event_dispatcher_->OnActorTaskSyncChange(
      ui::UiEventDispatcher::UpdateTaskStepProgress{
          .task_id = id_, .step_progress = step_progress_});
  if (changed) {
    service_->NotifyTaskStepProgressChanged(*this, step_progress_);
  }
}

void ActorTask::OnActRequested() {
  ui_event_dispatcher_->OnActorTaskSyncChange(
      ui::UiEventDispatcher::ActRequested{.task_id = id_});
}

void ActorTask::SetDelegateForTesting(
    base::WeakPtr<ActorTaskDelegate> delegate) {
  delegate_ = std::move(delegate);
}

void ActorTask::RecordFlowStateTransition(State old_state, State new_state) {
  CHECK(flow_logger_);
  using enum State;
  switch (new_state) {
    case kPausedByUser:
      flow_logger_->LogActuationPaused();
      return;
    case kWaitingOnUser:
      if (GetInterruptReason() == InterruptReason::kWaitingUserConfirmation) {
        flow_logger_->LogUserConfirmationRequired();
      }
      return;
    case kFinished:
      flow_logger_->LogTaskCompleted();
      return;
    case kCancelled: {
      const StoppedReason reason =
          std::get<InternalState::Completed>(task_state_).reason;
      if (reason == StoppedReason::kTimeout) {
        flow_logger_->LogActuationFailed(
            ActuationFlowLogger::ActuationTurnMetadata::UNKNOWN_FAILURE_REASON);
      } else {
        flow_logger_->LogTaskStoppedByUser(ToTaskDisposition(reason));
      }
      return;
    }
    case kFailed: {
      // Only a Chrome-side failure can come from the staged `ActionsResult`
      // failure. Policy aborts and model errors log an unknown reason.
      // TODO(b/596111161): No `StopTaskRequest::Reason` maps to
      // `StoppedReason::kChromeFailure` yet, so a server stop never logs a
      // staged failure from `Act()` or `ResumeTask()`. Extend the stop reason
      // proto and the adapter mapping.
      const bool use_pending_failure =
          std::get<InternalState::Completed>(task_state_).reason ==
          StoppedReason::kChromeFailure;
      const ActuationFlowLogger::FailureDetails failure =
          use_pending_failure ? flow_logger_->pending_failure().value_or(
                                    ActuationFlowLogger::FailureDetails())
                              : ActuationFlowLogger::FailureDetails();
      flow_logger_->LogActuationFailed(failure.reason,
                                       failure.action_result_code);
      return;
    }
    case kCreated:
      return;
    case kPausedByActor:
      flow_logger_->CancelUserConfirmation();
      return;
    case kActing:
    case kReflecting:
      // A user confirmation waits in kWaitingOnUser after an interrupt.
      // `LogUserProvidedResponse()` does nothing unless a confirmation is
      // pending.
      if (old_state == kPausedByUser) {
        flow_logger_->LogActuationResumed();
      } else if (old_state == kWaitingOnUser) {
        flow_logger_->LogUserProvidedResponse();
      }
      return;
  }
}

// static
ActorTask::State ActorTask::GetTaskStateFromStoppedReason(
    StoppedReason stopped_reason) {
  State final_state;
  switch (stopped_reason) {
    case StoppedReason::kUserStartedNewChat:
    case StoppedReason::kUserLoadedPreviousChat:
    case StoppedReason::kStoppedByUser:
    case StoppedReason::kUserNavigatedAway:
    case StoppedReason::kTabDetached:
    case StoppedReason::kShutdown:
    case StoppedReason::kTimeout:
      final_state = State::kCancelled;
      break;
    case StoppedReason::kTaskComplete:
      final_state = State::kFinished;
      break;
    case StoppedReason::kModelError:
    case StoppedReason::kChromeFailure:
    case StoppedReason::kAbortedByPolicy:
      final_state = State::kFailed;
      break;
  }
  return final_state;
}

}  // namespace actor
