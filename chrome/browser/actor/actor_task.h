// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_ACTOR_TASK_H_
#define CHROME_BROWSER_ACTOR_ACTOR_TASK_H_

#include <iosfwd>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "base/callback_list.h"
#include "base/cancelable_callback.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/supports_user_data.h"
#include "base/timer/elapsed_timer.h"
#include "base/types/pass_key.h"
#include "build/build_config.h"
#include "chrome/browser/actor/actor_flow_delegate.h"
#include "chrome/browser/actor/actor_navigation_throttle.h"
#include "chrome/browser/actor/actor_task_delegate.h"
#include "chrome/browser/actor/actor_task_options.h"
#include "chrome/browser/actor/actor_user_request.h"
#include "chrome/browser/actor/execution_engine.h"
#include "chrome/browser/actor/tools/tool_request.h"
#include "chrome/browser/glic/host/glic.mojom-forward.h"
#include "chrome/common/glic_enums.mojom.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/actor_ui_mode.h"
#include "components/actor/core/aggregated_journal.h"
#include "components/actor/core/task_id.h"
#include "components/actor/core/task_source_info.h"
#include "components/actor/public/mojom/actor_types.mojom-forward.h"
#include "components/optimization_guide/proto/features/actions_data.pb.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/visibility.h"
#include "content/public/common/buildflags.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_set.h"
#include "url/gurl.h"
#include "url/origin.h"

class Profile;
namespace content {
class NavigationEntry;
}  // namespace content
namespace actor {

class ActionTrackerForMetrics;
class ActorKeyedService;
class ActuationFlowLogger;
class EnterprisePolicyChecker;
class TabObservationStrategy;

namespace ui {
class UiEventDispatcher;
}
struct ToolResultWithLatencyInfo;

// Represents a task that Chrome is executing on behalf of the user.
//
// ActorTask tracks the state of a single interaction session and takes place
// over multiple "turns" (calls to Act()). Browser tabs that are involved in the
// task are added to the set of "controlled" tabs.  ActorTask can be in one of
// three high level states:
//
// * ActorControl: Only the actor is able to interact with controlled tabs
// * UserControl: Only the user is able to interact with controlled tabs
// * Completed: The task is no longer running.
//
// The task is created under actor control. It may be paused or resumed to move
// between actor and user control.
class ActorTask : public base::SupportsUserData {
 public:
  using ActCallback =
      base::OnceCallback<void(std::vector<ToolResultWithLatencyInfo>,
                              TabObservationStrategy)>;

  using AllowedSchemes = ExecutionEngine::AllowedSchemes;

  // Created only via ActorKeyedService::CreateTask or the CreateForTesting
  // method in this class.
  ActorTask(base::PassKey<ActorKeyedService, ActorTask>,
            ActorKeyedService& service,
            TaskId id,
            std::unique_ptr<ui::UiEventDispatcher> ui_event_dispatcher,
            const TaskSourceInfo& source_info,
            const EnterprisePolicyChecker* policy_checker,
            const ActorTaskOptions& options);
  ~ActorTask() override;

  ActorTask() = delete;
  ActorTask(const ActorTask&) = delete;
  ActorTask& operator=(const ActorTask&) = delete;

  static std::unique_ptr<ActorTask> CreateForTesting(
      ActorKeyedService& service,
      TaskId id,
      std::unique_ptr<ui::UiEventDispatcher> ui_event_dispatcher,
      const TaskSourceInfo& source_info,
      const EnterprisePolicyChecker* policy_checker,
      const ActorTaskOptions& options);

  TaskId id() const { return id_; }

  const TaskSourceInfo& source_info() const { return source_info_; }

  // ID of the transport session that started this task, or std::nullopt if the
  // task was not created through the browser actuator transport layer.
  const std::optional<std::string>& transport_session_id() const {
    return transport_session_id_;
  }
  // Sets the conversation associated with the task when it becomes available
  // after task creation. `conversation.id` must be non-empty, and overwriting
  // an existing conversation with a different value trips a CHECK.
  void SetConversation(TaskSourceInfo::Conversation conversation);

  glic::mojom::FeatureMode feature_mode() const { return feature_mode_; }

  // Returns true if navigations and critical actions performed during the task
  // should be excluded from Chrome history and critical action logging.
  bool skip_history_recording() const { return skip_history_recording_; }

  // Which browser UI this task shows.
  const ActorTaskUiOptions& ui_options() const { return ui_options_; }

  // Returns whether tools may interrupt the task to prompt the user to focus a
  // tab.
  bool can_interrupt_for_focus() const { return can_interrupt_for_focus_; }

  // Returns whether the task operates in exclusive mode on its target tabs
  // (retaining tabs across Act() turns and gating/confirming user UI
  // navigations).
  bool is_exclusive() const { return is_exclusive_; }

  std::optional<glic::mojom::InvocationSource> glic_initial_invocation_source()
      const {
    return glic_initial_invocation_source_;
  }

  bool IsExperimentalTriggering() const;

  const std::string& title() const { return title_; }
  base::WeakPtr<ActorTaskDelegate> delegate() const { return delegate_; }

  void SetNavigationDelegate(
      base::WeakPtr<ActorNavigationThrottle::Delegate> delegate) {
    navigation_delegate_ = std::move(delegate);
  }
  base::WeakPtr<ActorNavigationThrottle::Delegate> navigation_delegate() const {
    return navigation_delegate_;
  }

  const EnterprisePolicyChecker& policy_checker() const {
    return policy_checker_.get();
  }

  // Once a task leaves kCreated it should never go back. Once it enters
  // kFinished, kCancelled, or kFailed it should never change. These states are
  // granular; prefer using the Is[Actor|User]Controlled and IsCompleted methods
  // rather than querying `GetState()` directly.
  //
  // LINT.IfChange(State)
  // GENERATED_JAVA_ENUM_PACKAGE: org.chromium.chrome.browser.actor
  // GENERATED_JAVA_CLASS_NAME_OVERRIDE: ActorTaskState
  // These enum values are persisted to logs. Do not renumber or reuse numeric
  // values.
  enum class State {
    kCreated = 0,
    kActing = 1,
    kReflecting = 2,
    kPausedByActor = 3,
    kPausedByUser = 4,
    kCancelled = 5,
    kFinished = 6,
    kWaitingOnUser = 7,
    kFailed = 8,
    kMaxValue = kFailed,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/actor/histograms.xml:ActorTaskState,
  // //tools/metrics/histograms/metadata/actor/enums.xml:ActorTaskState)

  // LINT.IfChange(StoppedReason)
  // GENERATED_JAVA_ENUM_PACKAGE: org.chromium.chrome.browser.actor
  // The reason a task was stopped.
  enum class StoppedReason {
    kStoppedByUser = 0,
    kTaskComplete = 1,
    kModelError = 2,
    kChromeFailure = 3,
    kTabDetached = 4,
    kShutdown = 5,
    kUserStartedNewChat = 6,
    kUserLoadedPreviousChat = 7,
    kUserNavigatedAway = 8,
    kTimeout = 9,
    kAbortedByPolicy = 10,
    kMaxValue = kAbortedByPolicy,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/actor/histograms.xml:StoppedReason,
  // //tools/metrics/histograms/metadata/actor/enums.xml:StoppedReasonEnum,
  // //chrome/browser/actor/android/java/src/org/chromium/chrome/browser/actor/ActorMetrics.java:StoppedReasonName)

  enum class TaskDuration {
    kDefault = 0,
    kTransient = 1,
  };

  enum class InterruptReason {
    kUnknownReason = 0,
    kTaskComplete = 1,
    kWaitingUserInput = 2,
    kWaitingUserClarification = 3,
    kWaitingUserConfirmation = 4,
    kWaitingUserTakeOver = 5,
    kWaitingIrrelevantUserInput = 6,
    kWaitingUnsafeCounterAbuseVerdict = 7,
    kWaitingForExperimentalTriggeringConsent = 8,
    // Must be entered with `retain_user_control = false` (matching
    // `kWaitingUserConfirmation`) so `ActorTaskUiModelImpl` does not expose
    // `Resume` or `TakeOver` while a transport yield is pending.
    kWaitingUserNavigationConfirmation = 9,
    kMaxValue = kWaitingUserNavigationConfirmation,
  };

  State GetState() const;
  // TODO(bokan): This should be private (this class must be in control of its
  // state) but is used by tests. Make the tests friends (or update the tests)
  // and remove it from the public interface.
  void SetState(State new_state);

  // Only populated while in `State::kWaitingOnUser`; cleared on any transition
  // out of `State::kWaitingOnUser`.
  std::optional<InterruptReason> GetInterruptReason() const;

  TaskDuration get_task_duration() const { return duration_; }

  base::Time GetEndTime() const;

  void Act(std::vector<std::unique_ptr<ToolRequest>>&& actions,
           ActCallback callback);
  // Same as above, but also runs `on_actions_accepted` once the execution
  // engine accepts `actions`, right before the first of them starts. It never
  // runs if `actions` are rejected (e.g. because the task is paused, stopped or
  // already executing other actions, or a tab can't be added), or if a later
  // call to `Act()` supersedes this one before `actions` start.
  void Act(std::vector<std::unique_ptr<ToolRequest>>&& actions,
           base::OnceClosure on_actions_accepted,
           ActCallback callback);

  // Converts stopped_reason to the final state of the task.
  static State GetTaskStateFromStoppedReason(StoppedReason stopped_reason);

  // Sets State to `stop_reason` and cancels any pending actions.
  void Stop(StoppedReason stop_reason);

  // Pause() is called to indicate that either the actor or user is pausing
  // actor actions, determined by the `from_actor` flag. This will cancel any
  // in-progress action.
  void Pause(bool from_actor);

  // Resume() exits `State::kPausedByUser` or `State::kPausedByActor` back into
  // `State::kReflecting`. Does nothing for `State::kWaitingOnUser` (use
  // `Uninterrupt()` for interrupts). The caller is responsible for updating the
  // actor with the latest state of the browser.
  void Resume();

  // Pauses the task as the user if the actor controls it and records that the
  // user took over on `tab_handle`, then lets the task's flow delegate show
  // takeover UI. The pause and the record happen once per takeover, but the
  // flow delegate is told on every call so a repeated takeover can re-show its
  // UI. Does nothing once the task has completed.
  void TakeOver(tabs::TabHandle tab_handle);

  // Whether the user took over the task. Cleared when the actor controls the
  // task again or the task completes.
  bool IsTakenOver() const;

  // Indicate the task is blocked waiting for user input. The task remains in an
  // actor-controlled state unless `retain_user_control` is true, in which case
  // the user can interact with the task's tabs.
  void Interrupt(
      bool retain_user_control = false,
      InterruptReason interrupt_reason = InterruptReason::kUnknownReason);

  // Callback invoked synchronously with the user's validated `UserResponse` on
  // `AnswerUserRequest()`, or asynchronously via `PostTask` with `std::nullopt`
  // if the pending prompt is superseded or cancelled by exiting
  // `State::kWaitingOnUser`. Callers must bind weakly because posted
  // cancellations can run after `ActorTask` or `ActorKeyedService::Shutdown()`.
  using UserRequestResponseCallback =
      base::OnceCallback<void(std::optional<UserResponse>)>;

  // Enters (or updates in place) `State::kWaitingOnUser` under actor control
  // with a structured `UserRequest` that a Chrome task UI surface can answer
  // inline. `ActorTask` does not enforce client UI policy: callers are
  // responsible for checking whether the task's client surfaces inline Chrome
  // prompts before calling so a task is not parked waiting on an unanswerable
  // callback. `request.id` must be null; assigns a monotonic profile-scoped
  // `UserRequestId` and returns it, or returns `std::nullopt` (without invoking
  // `on_response`) if the task is stopping, pausing, paused, taken over, user-
  // controlled, or completed, or if `request` is not answerable. Superseding an
  // existing pending prompt asynchronously cancels the previous callback with
  // `std::nullopt`.
  std::optional<UserRequestId> InterruptWithUserRequest(
      InterruptReason interrupt_reason,
      UserRequest request,
      UserRequestResponseCallback on_response);

  // Returns the active inline `UserRequest` while in `State::kWaitingOnUser`,
  // or nullptr if none is pending.
  const UserRequest* GetPendingUserRequest() const;

  // Returns true while in `State::kWaitingOnUser` after an inline prompt was
  // answered or cleared, until the task exits `State::kWaitingOnUser`.
  bool IsUserRequestResolved() const;

  // Programmatically clears a matching pending `UserRequest` without invoking
  // its callback, marking it resolved for the remainder of this interrupt.
  void ClearPendingUserRequest(UserRequestId request_id);

  // Delivers a validated `UserResponse` to the active pending `UserRequest`,
  // invoking `on_response` before notifying task-state observers. Returns true
  // if delivered, or false if no matching valid prompt is active.
  bool AnswerUserRequest(UserResponse response);

  // Exits `State::kWaitingOnUser` (entered via `Interrupt()`, which pauses
  // rather than cancels an ongoing `Act()`), unlike `Resume()`, which exits
  // `State::kPausedByUser` or `State::kPausedByActor` (entered via `Pause()`,
  // which cancels any ongoing `Act()`). `new_state` is the target state to
  // transition into; pass `std::nullopt` to transition to `State::kActing` if
  // an `Act()` call is currently executing or `State::kReflecting` otherwise.
  void Uninterrupt(std::optional<State> new_state);

  // Cancels any pending actions. Returns true if the task is still running, and
  // false otherwise.
  bool CancelOngoingActions(mojom::ActionResultCode reason);

  // Called when the user initiates a browser UI navigation away from a surface
  // controlled by a non-exclusive task (`!is_exclusive()`). Cancels any
  // in-flight Act() with `kUserNavigatedAway` and detaches the surface from the
  // task without stopping the task.
  void OnUserNavigatedAwayFromSurface(ActorSurfaceHandle actor_surface_handle);

  // Returns true if the task is paused (`kPausedByActor` or `kPausedByUser`).
  // Unlike `IsUnderUserControl()`, this is false for `kWaitingOnUser` even when
  // `retain_user_control` was passed to `Interrupt()`.
  bool IsPaused() const;

  // Returns true if the task hasn't completed and is under control of the user.
  // That is, the actor cannot send actions and the user is able to interact
  // with the task's tabs (either paused via `Pause()` or interrupted with
  // `retain_user_control = true`).
  bool IsUnderUserControl() const;

  // Returns true if the task hasn't completed and is under control of the
  // actor. That is, the user is unable to interact with the task's tabs.
  bool IsUnderActorControl() const;

  // Returns true if the task has completed, either successfully or cancelled.
  bool IsCompleted() const;
  static bool IsCompletedState(State state);

  // Only populated once the task has completed via `Stop()`.
  std::optional<StoppedReason> stopped_reason() const;

  ExecutionEngine& GetExecutionEngine() const;

  // Add/remove the given surface to the set of pages this task is operating
  // over and notify the UI if this is a new page for the task. Added pages
  // will enter actuation mode and be kept as visible. If `stop_task_on_detach`
  // is true, then the task will be stopped when the page goes away: its tab is
  // closed, or its headless page is destroyed.
  using AddTabCallback = base::OnceCallback<void(mojom::ActionResultPtr)>;
  void AddActorSurface(ActorSurfaceHandle actor_surface_handle,
                       bool stop_task_on_detach,
                       AddTabCallback callback);
  void RemoveActorSurface(ActorSurfaceHandle actor_surface_handle);

  // Transient version of the above. The page will enter the same
  // simulated-visible state but only until the next call to Act. Until then it
  // will always be be included in the LastActedTabs set.
  void ObserveActorSurfaceOnce(ActorSurfaceHandle actor_surface_handle);

  // Returns true if the given surface is part of this task's set.
  bool HasActorSurface(ActorSurfaceHandle actor_surface_handle) const;

  // Returns true if the given surface is tracked by this task, either in its
  // controlled set or in its transient observe-only set (unfiltered by current
  // observation eligibility). Used for lifecycle/detach tracking.
  bool IsTrackingActorSurface(ActorSurfaceHandle actor_surface_handle) const;

  // Returns true if the given surface is part of this task's controlled set
  // and the task is under actor control.
  bool IsActingOnActorSurface(ActorSurfaceHandle actor_surface_handle) const;

  // Returns true if the surface's page was on `entry`, at its current URL,
  // while the actor controlled it, i.e. the entry was shared with the actor.
  bool IsHistoryEntryReachedByTask(ActorSurfaceHandle actor_surface_handle,
                                   const content::NavigationEntry& entry) const;

  size_t GetHistoryEntriesReachedCountForTesting(
      ActorSurfaceHandle actor_surface_handle) const;

  using ActorSurfaceHandleSet = absl::flat_hash_set<ActorSurfaceHandle>;

  // The set of surfaces that have been acted on at any point during this task.
  ActorSurfaceHandleSet GetActorSurfaces() const;

  // The set of surfaces that were acted on by the last call to Act.
  ActorSurfaceHandleSet GetLastActedActorSurfaces() const;

  // The surface that was most recently added or actuated on. Unlike
  // GetActorSurfaces() and GetLastActedActorSurfaces(), this handle is
  // preserved after task completion.
  ActorSurfaceHandle GetLastActuatedActorSurface() const;

  // Returns the last committed primary main frame origin for `web_contents`
  // that was not an error document while tracked by this task, or an opaque
  // origin if none has been observed.
  url::Origin GetLastCommittedNonErrorOrigin(
      const content::WebContents* web_contents) const;

  base::WeakPtr<ActorTask> GetWeakPtr();

  Profile* GetProfile() const;

  ActionTrackerForMetrics& action_tracker_for_metrics() const {
    return *action_tracker_for_metrics_;
  }

  // Returns the browser actuator flow logger for this task, or nullptr for
  // non-browser-actuator tasks or when flow logging is disabled.
  ActuationFlowLogger* flow_logger() const { return flow_logger_.get(); }

  ActorKeyedService& actor_keyed_service() const { return service_.get(); }
  ui::UiEventDispatcher& ui_event_dispatcher() const {
    return *ui_event_dispatcher_;
  }

  bool has_visible_tab() const { return has_visible_tab_; }
  bool is_in_pip() const { return is_in_pip_; }
#if BUILDFLAG(IS_ANDROID)
  void SetIsInPip(bool is_in_pip);
#endif
  ActorUiMode GetUiMode() const;

  // These observations will be added to the final ActionsResult returned by the
  // task. This is currently only used by the load and extract content tool. A
  // check ensures that feature is enabled.
  void AddAdditionalTabObservations(
      std::vector<optimization_guide::proto::TabObservation> tab_observations);

  const std::vector<optimization_guide::proto::TabObservation>&
  GetAdditionalTabObservations() const {
    return additional_tab_observations_;
  }

  // Method to be called when a surface this task acts on or observes is about
  // to go away: its tab is closing (ActorTabStripTrackerDesktop) or the
  // headless surface is being destroyed (ActorKeyedService). Stops the task if
  // the surface was added with `stop_task_on_detach`; otherwise removes the
  // surface from the task so the task keeps running and observers are notified.
  void OnActorSurfaceWillDetach(ActorSurfaceHandle actor_surface_handle);

  // Called when a headless surface in this task's set has become a tab
  // (`ActorKeyedService::PromoteHeadlessActorSurface()`). Runs the tab-only
  // setup that `AddActorSurface()` skips for a headless surface: tells the UI
  // about the tab, even while the task is paused, recomputes tab visibility,
  // and follows the tab's contents across discards for as long as the surface
  // remains in the task (including while paused). Does nothing if the surface
  // isn't in the set.
  void OnActorSurfacePromoted(ActorSurfaceHandle actor_surface_handle);

  const std::string& step_progress() const { return step_progress_; }
  void SetStepProgress(std::string step_progress);
  // Sends UiEventDispatcher::ActRequested, which tells ActorUiStateManager
  // that a client requested an act. Call this before validating the request,
  // so that requests that fail before Act() also reach ActorUiStateManager.
  // This method does not change the task state.
  void OnActRequested();

  void SetDelegateForTesting(base::WeakPtr<ActorTaskDelegate> delegate);

 private:
  class ActorControlledTabState : public content::WebContentsObserver {
   public:
    ActorControlledTabState(ActorTask* task,
                            ActorSurfaceHandle actor_surface_handle,
                            bool stop_task_on_detach);
    ~ActorControlledTabState() override;

    void SetContents(content::WebContents* web_contents);

    // content::WebContentsObserver overrides
    void PrimaryPageChanged(content::Page& page) override;
    void OnVisibilityChanged(content::Visibility visibility) override;
    void DidFinishNavigation(
        content::NavigationHandle* navigation_handle) override;

    class LastNonErrorOriginObserver final
        : public content::WebContentsObserver {
     public:
      LastNonErrorOriginObserver();
      ~LastNonErrorOriginObserver() override;

      // Starts observing `contents` and initializes `last_non_error_origin_`
      // from its current primary main frame (or resets it to an opaque origin
      // if `contents` is null, has no main frame, or is on an error document).
      void StartObserving(content::WebContents* contents);
      // Switches observation to `contents` (e.g. across a tab discard, or
      // detaching with nullptr) without resetting `last_non_error_origin_`.
      void ObservePreservingOrigin(content::WebContents* contents);

      const url::Origin& last_non_error_origin() const {
        return last_non_error_origin_;
      }

      // content::WebContentsObserver:
      void PrimaryPageChanged(content::Page& page) override;
      void AboutToBeDiscarded(content::WebContents* new_contents) override;
      void WebContentsDestroyed() override;

     private:
      url::Origin last_non_error_origin_;
    };

    // Parent task
    raw_ptr<ActorTask> task;
    // The surface whose page this state observes.
    const ActorSurfaceHandle actor_surface_handle;
    // Tracks the last committed non-error primary main frame origin even while
    // the task is paused and `ActorControlledTabState` detaches its own
    // WebContents observation.
    LastNonErrorOriginObserver last_non_error_origin_observer;
    // Keeps the tab in "actuation mode". The runner is present when the tab is
    // actively being kept awake and is reset during pause.
    base::ScopedClosureRunner actuation_runner;
    // When a tab is active, external popup menus are disabled. This runner
    // allows external popups to be created again.
#if BUILDFLAG(IS_MAC) && BUILDFLAG(USE_EXTERNAL_POPUP_MENU)
    base::ScopedClosureRunner reenable_external_popups;
#endif  // BUILDFLAG(IS_MAC) && BUILDFLAG(USE_EXTERNAL_POPUP_MENU)

    // Subscription for TabInterface::WillDiscardContents.
    base::CallbackListSubscription content_discarded_subscription;

    // Whether to stop the task when the tab is detached.
    bool stop_task_on_detach = true;
  };

  // Internal state machine pairing `State` with state-scoped payloads so
  // illegal cross-field combinations (e.g. stale interrupt reasons or takeover
  // flags outside user-controlled states) cannot be represented.
  struct InternalState {
    struct Created {};
    struct Acting {};
    struct Reflecting {};
    struct Paused {
      bool by_actor = false;
      bool taken_over = false;
    };
    struct PendingUserRequest {
      PendingUserRequest(UserRequest request,
                         UserRequestResponseCallback on_response);
      PendingUserRequest(PendingUserRequest&&) noexcept;
      PendingUserRequest& operator=(PendingUserRequest&&) noexcept;
      ~PendingUserRequest();

      UserRequest request;
      UserRequestResponseCallback on_response;
    };

    // Sentinel stored in `WaitingOnUser::user_request` once an inline prompt
    // was answered or cleared, preventing UI surfaces from flashing a passive
    // fallback prompt before `Uninterrupt()` exits `State::kWaitingOnUser`.
    // Carries the resolved `request_id` so `AnswerUserRequest()` can tell
    // whether `on_response` resolved a different prompt.
    struct ResolvedUserRequest {
      UserRequestId request_id;
    };

    struct WaitingOnUser {
      enum class Control {
        // Actor retains page control while waiting (e.g. confirmation prompt).
        kActor,
        // User controls the page during the interrupt, without taking over.
        kUser,
        // User controls the page and explicitly took over via `TakeOver()`.
        kUserTakenOver,
      };

      std::optional<InterruptReason> reason;
      Control control = Control::kActor;
      // `std::monostate` represents a passive interrupt with no inline prompt.
      std::variant<std::monostate, PendingUserRequest, ResolvedUserRequest>
          user_request;
    };
    struct Completed {
      // Terminal `State` is derived from `reason`; enter only via `Stop()`.
      StoppedReason reason;
    };

    using Variant = std::
        variant<Created, Acting, Reflecting, Paused, WaitingOnUser, Completed>;
  };

  // Transitions a tab/contents into a state where only the actor is responsible
  // for interacting with the tab.
  void DidTabEnterActorControl(ActorSurfaceHandle actor_surface_handle);
  void DidContentsEnterActorControl(ActorControlledTabState* state,
                                    content::WebContents* contents);

  // Makes `state` follow `tab`'s contents when the tab discards them.
  void ObserveTabDiscard(ActorControlledTabState& state,
                         tabs::TabInterface& tab);

  // Tells the UI that `tab_handle` was added to this task. `callback` runs once
  // the UI is done.
  void NotifyUiOfAddedTab(ActorSurfaceHandle actor_surface_handle,
                          tabs::TabHandle tab_handle,
                          AddTabCallback callback);
  void DispatchUiAddTab(ActorSurfaceHandle actor_surface_handle,
                        tabs::TabHandle tab_handle,
                        AddTabCallback callback);

  // Returns the task state to report to `UiEventDispatcher`, rewriting
  // user-controlled `WaitingOnUser` states to `kPausedByActor`.
  State GetUiTaskState() const;

  // Notifies the UI event dispatcher after a headless surface is promoted to
  // `tab_handle`, provided the task is still actor-controlled.
  void NotifyUiOfPromotedTab(tabs::TabHandle tab_handle);

  // Notifies the flow delegate that `tab_handle` was added if the task and tab
  // are still live.
  void NotifyFlowDelegateOfAddedTab(tabs::TabHandle tab_handle);

  // Transitions the tab from being actor controlled back to user being able to
  // interact with in.
  void DidTabExitActorControl(ActorSurfaceHandle actor_surface_handle);
  void DidContentsExitActorControl(ActorControlledTabState* state,
                                   content::WebContents* contents);

  // Removes the JavaScriptDialogInterceptor UserData from `contents` unless
  // another active task is still acting on `actor_surface_handle`.
  void MaybeRemoveJavaScriptDialogInterceptor(
      ActorSurfaceHandle actor_surface_handle,
      content::WebContents& contents);

  // Returns true if the surface does not exist or belongs to a different
  // profile than the task, and logs an error to the journal.
  bool CheckCrossProfileAndLog(ActorSurface* actor_surface,
                               ActorSurfaceHandle actor_surface_handle,
                               std::string_view method_name);

  // Records `contents`' current history entry as reached on the surface.
  void RecordHistoryEntryReachedByTask(ActorSurfaceHandle actor_surface_handle,
                                       content::WebContents& contents);

  // Carries reached entries over to `new_contents` when the tab is discarded.
  void RemapHistoryEntriesReachedByTask(ActorSurfaceHandle actor_surface_handle,
                                        content::WebContents& old_contents,
                                        content::WebContents& new_contents);

  // Records the entry a navigation committed to, if the actor controls the
  // surface.
  void OnNavigationFinishedOnSurface(ActorSurfaceHandle actor_surface_handle,
                                     content::NavigationHandle& handle);

  // Callback from TabInterface for when the WebContents change.
  void HandleDiscardContents(tabs::TabInterface* tab,
                             content::WebContents* old_contents,
                             content::WebContents* new_contents);

  void OnFinishedAct(std::vector<ToolResultWithLatencyInfo> action_results,
                     TabObservationStrategy observation_strategy);

  // Clears the task's tab state unless it retains tabs between calls to Act().
  // This removes all controlled and observed surfaces and drops additional tab
  // observations. State on the execution engine is kept.
  void ClearTabStateIfNotRetainingTabs();

  void ResetToObserveTabsSet();
  void ResetAdditionalTabObservations();

  // Recomputes the visible tab. This is necessary to capture the previous
  // visibility state for UpdateVisibilityTimes() when called after
  // ActorControlledTabState::OnVisibilityChanged() is fired.
  void RecomputeHasVisibleTab();
  void UpdateVisibilityTimes();

  void DidEarlyAddTabs(std::vector<std::unique_ptr<ToolRequest>>&& actions,
                       base::OnceClosure on_actions_accepted,
                       std::vector<mojom::ActionResultPtr> add_tab_results);

  void RecordFlowStateTransition(State old_state, State new_state);

  static State GetStateOf(const InternalState::Variant& state);
  void TransitionTo(InternalState::Variant next_state);
  void PostCancelPendingUserRequest(InternalState::WaitingOnUser& waiting);
  void PauseInternal(bool from_actor, bool taken_over);
  void RemoveActorSurfaceInternal(ActorSurfaceHandle actor_surface_handle,
                                  bool notify_surfaces_changed);

  InternalState::Variant task_state_ = InternalState::Created{};

  // Non-null only while `Stop()` is cancelling in-flight work before entering
  // `InternalState::Completed`, via `base::AutoReset`.
  std::optional<StoppedReason> stopping_reason_;

  // True only while `PauseInternal()` is cancelling in-flight work before
  // entering `InternalState::Paused`, via `base::AutoReset`.
  bool is_pausing_ = false;

  const raw_ref<ActorKeyedService> service_;

  TaskId id_;

  TaskSourceInfo source_info_;

  const std::optional<std::string> transport_session_id_;

  // The time at which the task was created.
  base::TimeTicks create_time_;

  // The time at which the task was completed or cancelled.
  base::Time end_time_;

  std::unique_ptr<ActionTrackerForMetrics> action_tracker_for_metrics_;

  // Declared before `execution_engine_` so it outlives tool execution and
  // flushes any remaining open flow steps on teardown.
  std::unique_ptr<ActuationFlowLogger> flow_logger_;

  // This is used by and should be kept above `execution_engine_`.
  std::unique_ptr<ui::UiEventDispatcher> ui_event_dispatcher_;

  // The engine responsible for actually processing and invoking a list of
  // ToolRequests. Always non-null.
  std::unique_ptr<ExecutionEngine> execution_engine_;

  base::SafeRef<AggregatedJournal> journal_;

  // The title does not change for the lifetime of a task.
  const std::string title_;

  // The task duration type does not change for the lifetime of a task.
  const TaskDuration duration_;

  // The feature mode for the task.
  const glic::mojom::FeatureMode feature_mode_;

  // Whether navigations and critical actions performed during the task should
  // be excluded from Chrome history and critical action logging.
  const bool skip_history_recording_ = false;

  // Read from the task's ActorFlowDelegate when the task was created.
  const ActorTaskUiOptions ui_options_;

  // Invocation source that first opened the Glic instance this task was
  // created from. nullopt for tasks not created via Glic.
  const std::optional<glic::mojom::InvocationSource>
      glic_initial_invocation_source_;

  // Whether the task operates in exclusive mode on its target tabs. When false,
  // `controlled_tabs_`, `to_observe_tabs_` and `additional_tab_observations_`
  // are cleared each time Act() completes, and browser-initiated user UI
  // navigations proceed without origin gating or stopping the task.
  const bool is_exclusive_ = true;

  // Whether tools may interrupt the task to prompt the user to focus a tab.
  const bool can_interrupt_for_focus_ = true;

  // The callback to notify the client of the result of calling Act().
  ActCallback callback_for_act_;

  using DidAddTabsCallback =
      base::CancelableOnceCallback<void(std::vector<mojom::ActionResultPtr>)>;
  DidAddTabsCallback did_add_tabs_callback_;

  using OnFinishedActCallback =
      base::CancelableOnceCallback<void(std::vector<ToolResultWithLatencyInfo>,
                                        TabObservationStrategy)>;
  OnFinishedActCallback on_finished_act_callback_;

  // A timer for the current state.
  base::ElapsedTimer current_state_timer_;
  // An accumulation of elapsed times for previous "active" states. i.e. the
  // actor is controlling the task and not waiting on a user action.
  base::TimeDelta total_actor_controlled_active_time_;

  // A timer for the current actuation period.
  base::ElapsedTimer visibility_timer_;
  // Whether any of the controlled tabs is visible.
  bool has_visible_tab_ = false;
  bool is_in_pip_ = false;
  // Total time this task has been actuating while a tab was visible.
  base::TimeDelta total_time_visible_;
  // Total time this task has been actuating with no tabs visible.
  base::TimeDelta total_time_not_visible_;

  // A map from an ActorSurfaceHandle to the state associated with the
  // associated tab. The presence of a surface in this map signifies that its
  // tab is part of this task.
  absl::flat_hash_map<ActorSurfaceHandle,
                      std::unique_ptr<ActorControlledTabState>>
      controlled_tabs_;

  // An additional set of tabs, keyed by surface handle, to capture for
  // observations at the end of an Act turn. Reset at the beginning of each
  // call to Act.
  absl::flat_hash_map<ActorSurfaceHandle,
                      std::unique_ptr<ActorControlledTabState>>
      to_observe_tabs_;

  // The surface handle of the tab most recently added for actuation, preserved
  // across task completion.
  ActorSurfaceHandle last_actuated_tab_;

  // History entries reached by the task, per surface: entry ID to the URL it
  // had. Kept even if a surface is removed and re-added.
  absl::flat_hash_map<ActorSurfaceHandle, absl::flat_hash_map<int, GURL>>
      history_entries_reached_by_task_;

  // A set of additional tab observations performed directly by the tools.
  std::vector<optimization_guide::proto::TabObservation>
      additional_tab_observations_;

  // Running number of actions taken in the current state.
  size_t actions_in_current_state_ = 0;
  // Running number of actions this task has taken.
  size_t total_number_of_actions_ = 0;
  // Number of interruptions
  size_t total_number_of_interruptions_ = 0;

  // Progress text for the current step.
  std::string step_progress_;

  // This is owned by actor keyed service which owns this class.
  const raw_ref<const EnterprisePolicyChecker> policy_checker_;

  // Delegate for task-related events.
  base::WeakPtr<ActorTaskDelegate> delegate_;

  // Delegate for flow-specific UI behavior.
  const base::WeakPtr<ActorFlowDelegate> flow_delegate_;

  base::WeakPtr<ActorNavigationThrottle::Delegate> navigation_delegate_;

  base::WeakPtrFactory<ActorTask> weak_ptr_factory_{this};
};

std::ostream& operator<<(std::ostream& os, const ActorTask::State& state);
std::string ToString(const ActorTask::State& state);

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_ACTOR_TASK_H_
