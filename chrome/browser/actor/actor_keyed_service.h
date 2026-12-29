// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_ACTOR_KEYED_SERVICE_H_
#define CHROME_BROWSER_ACTOR_ACTOR_KEYED_SERVICE_H_

#include <compare>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "base/callback_list.h"
#include "base/compiler_specific.h"
#include "base/containers/flat_set.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/observer_list.h"
#include "base/scoped_observation.h"
#include "base/supports_user_data.h"
#include "base/timer/timer.h"
#include "base/types/expected.h"
#include "base/types/pass_key.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_task_delegate.h"
#include "chrome/browser/actor/actor_task_options.h"
#include "chrome/browser/actor/actor_user_request.h"
#include "chrome/browser/actor/task_ui/buildflags.h"
#include "chrome/browser/actor/tools/registry/tool_registry.h"
#include "chrome/browser/actor/tools/tool_result.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/page_content_annotations/multi_source_page_context_fetcher.h"
#include "chrome/browser/profiles/profile_observer.h"
#include "chrome/common/actor/action_result.h"
#include "chrome/common/actor_webui.mojom.h"
#include "chrome/common/buildflags.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/aggregated_journal.h"
#include "components/actor/core/task_id.h"
#include "components/actor/core/task_source_info.h"
#include "components/download/content/public/all_download_item_notifier.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/page_content_annotations/content/page_context_fetcher.h"
#include "components/sessions/core/session_id.h"
#include "components/tabs/public/tab_interface.h"

class BrowserWindowInterface;
class Profile;

namespace content {
class BrowserContext;
}  // namespace content

namespace optimization_guide::proto {
class AgentContainerConfig;
}  // namespace optimization_guide::proto

namespace actor {
class AggregatedJournalFileSerializer;
namespace ui {
class ActorUiStateManager;
class ActorUiStateManagerInterface;
class UiEventDispatcher;
}  // namespace ui

class ActorEnterprisePolicyChecker;
class ActorKeyedService;
class ActorKeyedServiceFactory;
class ActorSurfaceRegistry;
class ActorTaskUiModel;
class ChromeActuationTransportHandlerFactory;
class EnterprisePolicyChecker;
class ActorTaskMetadata;
class HeadlessWebContentsManager;
class ToolRequest;
class TabObservationStrategy;

// Owns a headless actor surface created by
// ActorKeyedService::CreateHeadlessActorSurface(), and destroys it through
// ActorKeyedService::DestroyHeadlessActorSurface() when it goes out of scope.
// Whoever holds it decides how long the headless page lives.
class ScopedHeadlessActorSurface {
 public:
  ScopedHeadlessActorSurface(base::PassKey<ActorKeyedService>,
                             ActorSurfaceHandle actor_surface_handle,
                             base::OnceClosure destroyer);
  ScopedHeadlessActorSurface(const ScopedHeadlessActorSurface&) = delete;
  ScopedHeadlessActorSurface& operator=(const ScopedHeadlessActorSurface&) =
      delete;
  ScopedHeadlessActorSurface(ScopedHeadlessActorSurface&& other);
  ~ScopedHeadlessActorSurface();

  ActorSurfaceHandle actor_surface_handle() const {
    return actor_surface_handle_;
  }

  // Gives up ownership without destroying the surface and returns its handle;
  // the caller becomes responsible for the surface. Leaves this object empty.
  [[nodiscard]] ActorSurfaceHandle ReleaseOwnership(
      base::PassKey<ActorKeyedService>);

 private:
  // The headless surface this object owns.
  ActorSurfaceHandle actor_surface_handle_;
  // Runs ActorKeyedService::DestroyHeadlessActorSurface() on destruction.
  base::ScopedClosureRunner destroyer_;
};

// This class owns all ActorTasks for a given profile. ActorTasks are kept in
// memory until the process is destroyed.
class ActorKeyedService : public KeyedService,
                          public base::SupportsUserData,
                          public ProfileObserver,
                          public download::AllDownloadItemNotifier::Observer {
 public:
  explicit ActorKeyedService(Profile* profile);
  ActorKeyedService(const ActorKeyedService&) = delete;
  ActorKeyedService& operator=(const ActorKeyedService&) = delete;
  ~ActorKeyedService() override;

  void Shutdown() override;

  // Convenience method, may return nullptr.
  static ActorKeyedService* Get(content::BrowserContext* context);

  const std::map<TaskId, const ActorTask*> GetActiveTasks() const;

  size_t GetActiveTasksCount() const;

  std::vector<TaskId> FindTaskIdsInActive(
      base::FunctionRef<bool(const ActorTask&)> predicate) const;

  // Returns the IDs of active tasks that use `actor_surface_handle` or last
  // acted on it.
  std::vector<TaskId> FindActiveTaskIdsForActorSurface(
      ActorSurfaceHandle actor_surface_handle) const;

  // Stop and synchronously destroy all active and pending-delete tasks for
  // testing only.
  void ResetForTesting();

  using AllowedSchemes = ActorTask::AllowedSchemes;

  // Starts a new task with an execution engine and returns the new task's id.
  // `options` contains information used to initialize the task.
  // The provided `policy_checker` and `ui_state_manager` must be non-null and
  // must outlive the ActorTask.
  //
  // If `options.execution_mode` is HEADLESS, `options` has no initial surface,
  // and `SupportsHeadlessSurfaceCreation()` is true, CreateTaskWithOptions()
  // creates a headless surface for the task. This service destroys the surface
  // when the task completes.
  TaskId CreateTask(
      const TaskSourceInfo& source_info,
      const EnterprisePolicyChecker* policy_checker,
      AllowedSchemes allowed_schemes = AllowedSchemes::kRequireHttpsOrHttp);
  TaskId CreateTaskWithOptions(
      const TaskSourceInfo& source_info,
      const EnterprisePolicyChecker* policy_checker,
      actor::ui::ActorUiStateManagerInterface* ui_state_manager,
      ActorTaskOptions options = {});
  TaskId CreateTaskForTesting(
      std::unique_ptr<actor::ui::UiEventDispatcher> ui_event_dispatcher,
      const TaskSourceInfo& source_info,
      const EnterprisePolicyChecker* policy_checker,
      ActorTaskOptions options = {});
  // Creates a task using the service's `ActorUiStateManager` with custom
  // options.
  TaskId CreateTaskWithOptionsForTesting(
      const TaskSourceInfo& source_info,
      const EnterprisePolicyChecker* policy_checker,
      ActorTaskOptions options);

  // Executes the given ToolRequest actions using the execution engine for the
  // given task id.
  using PerformActionsCallback = base::OnceCallback<void(
      std::vector<ToolResultWithLatencyInfo> /* action_results */,
      TabObservationStrategy /* observation_strategy */)>;
  void PerformActions(TaskId task_id,
                      std::vector<std::unique_ptr<ToolRequest>>&& actions,
                      ActorTaskMetadata task_metadata,
                      PerformActionsCallback callback);
  // Same as above, but also runs `on_actions_accepted` once the task accepts
  // `actions`, right before the first of them starts. See `ActorTask::Act()`.
  void PerformActions(TaskId task_id,
                      std::vector<std::unique_ptr<ToolRequest>>&& actions,
                      ActorTaskMetadata task_metadata,
                      base::OnceClosure on_actions_accepted,
                      PerformActionsCallback callback);

  // Stops a task by its ID, `stop_reason` determines the reason for the task
  // stopping.
  void StopTask(TaskId task_id, ActorTask::StoppedReason stop_reason);

  // Returns the task with the given ID. Returns nullptr if the task does not
  // exist.
  ActorTask* GetTask(TaskId task_id);

  // The associated journal for the associated profile.
  AggregatedJournal& GetJournal() LIFETIME_BOUND { return journal_; }

  // The registry of surfaces the actor can act on for the associated profile.
  ActorSurfaceRegistry& GetSurfaceRegistry() LIFETIME_BOUND;

  // Creates a headless actor surface: a page with no tab and no window. It
  // lives until the returned object is destroyed, or until this service shuts
  // down.
  [[nodiscard]] ScopedHeadlessActorSurface CreateHeadlessActorSurface();

  // Destroys the headless actor surface `actor_surface_handle` and its page.
  // First tells the tasks acting on or observing it, while the page is still
  // alive, through ActorTask::OnActorSurfaceWillDetach(). A no-op if the
  // surface is already gone, or after Shutdown(). `actor_surface_handle` must
  // not refer to a tab-backed surface.
  void DestroyHeadlessActorSurface(ActorSurfaceHandle actor_surface_handle);

  // Moves the page of the headless surface owned by `owner` into a new tab at
  // the end of `window`'s tab strip and selects it (`window` isn't activated).
  // The surface keeps its handle. On success, the tab strip owns the page,
  // `owner` is empty, and the new tab is returned (or nullptr if an observer
  // synchronously closes the tab during promotion). Returns nullptr and leaves
  // `owner` unchanged if `owner` is empty or no longer headless, or if `window`
  // is closing, isn't a normal window, or belongs to another profile.
  // TODO(b/573589111): Make this work on Android, where a failed insert
  // destroys the page.
  tabs::TabInterface* PromoteHeadlessActorSurface(
      ScopedHeadlessActorSurface& owner,
      BrowserWindowInterface& window);

  // Returns true if `task_id` currently owns a live headless surface with
  // handle `actor_surface_handle` that can be promoted via
  // `PromoteHeadlessActorSurfaceForTask()`.
  bool HasTaskOwnedHeadlessSurface(
      TaskId task_id,
      ActorSurfaceHandle actor_surface_handle) const;

  // Promotes the task-owned headless surface for `task_id` into a new tab in
  // `window`, transferring ownership from the task to the tab strip. On
  // success, returns the new tab (or nullptr if an observer synchronously
  // closes the tab during promotion, after ownership has already been
  // transferred). Returns nullptr and leaves ownership unchanged if `task_id`
  // has no task-owned headless surface or promotion validation fails.
  tabs::TabInterface* PromoteHeadlessActorSurfaceForTask(
      TaskId task_id,
      BrowserWindowInterface& window);

  // Moves the page of the tab-backed surface `actor_surface_handle` out of its
  // tab and keeps it as a headless page; the tab is closed (and its window too,
  // if it was the last tab). The surface keeps its handle and ActorTabData. On
  // success, the caller owns the page through the returned object, as with
  // CreateHeadlessActorSurface().
  // TODO(b/573589111): Verify and test this on Android.
  [[nodiscard]] std::optional<ScopedHeadlessActorSurface>
  DemoteTabToHeadlessActorSurface(ActorSurfaceHandle actor_surface_handle);

  // Lets tests call the ActorSurfaceRegistry methods reserved for this class.
  static base::PassKey<ActorKeyedService> GetPassKeyForTesting() {
    return base::PassKey<ActorKeyedService>();
  }

  // Lets tests check which pages the headless manager owns.
  HeadlessWebContentsManager& GetHeadlessWebContentsManagerForTesting()
      LIFETIME_BOUND;

  // The shared browser tool registry for the associated profile.
  const ToolRegistry& tool_registry() const LIFETIME_BOUND {
    return tool_registry_;
  }

  // The associated ActorUiStateManager for the associated profile.
  ui::ActorUiStateManager* GetActorUiStateManager(
      base::PassKey<ui::ActorUiStateManager>);

  // Returns the per-profile task UI model for surfaces outside the tab. Null
  // after `Shutdown()`, which destroys the model, so observers must stop
  // observing it before then.
  ActorTaskUiModel* GetActorTaskUiModel();
  // Replaces the per-profile task UI model for tests. Must be called before
  // any UI surface observes the model.
  void SetActorTaskUiModelForTesting(std::unique_ptr<ActorTaskUiModel> model);
#if BUILDFLAG(ENABLE_ACTOR_TASK_UI_FAKE_SCENARIO)
  // Replaces the default task UI model with a fake for trying the UI without
  // a server (`--actor-task-ui-fake-scenario`). Called only during factory
  // construction, before any UI surface observes the model.
  void SetActorTaskUiModel(base::PassKey<ActorKeyedServiceFactory>,
                           std::unique_ptr<ActorTaskUiModel> model);
#endif

  // Returns true if there is a task that is actively (i.e. not paused) acting
  // in the given `tab`.
  bool IsActiveOnTab(const tabs::TabInterface& tab) const;

  // Returns an ActorTask which has the given surface in its set. Returns null
  // if no task has `actor_surface_handle`. Note: a returned task may be paused.
  ActorTask* GetTaskFromActorSurface(
      ActorSurfaceHandle actor_surface_handle) const;

  Profile* GetProfile();

  using TabObservationResult =
      page_content_annotations::FetchPageContextResultCallbackArg;
  // Request a TabObservation be generated from the given surface.
  void RequestActorSurfaceObservation(
      ActorSurfaceHandle actor_surface_handle,
      TaskId task_id,
      std::optional<page_content_annotations::ScreenshotOptions::
                        ScreenshotCollectionOptions>
          screenshot_collection_options,
      base::OnceCallback<void(TabObservationResult)> callback);

  // A TabObservationResult may return the successful side of the base::expected
  // but the partial errors in the FetchPageContextResult may be considered a
  // failing result for actor. Returns a failing string in any case the result
  // isn't usable for actor. Returns nullopt if the result is fully successful.
  static std::optional<std::string> ExtractErrorMessageIfFailed(
      const TabObservationResult& result);

  using TaskStateChangedCallback = base::RepeatingCallback<void(ActorTask&)>;
  // Registers a callback to be notified of state changes for any task. Also
  // fires on `ActorTask::TakeOver()` and pending `UserRequest` updates even
  // when the task's `State` does not change (for example, when already under
  // user control or superseding/resolving a prompt in `kWaitingOnUser`). The
  // callback receives a reference to the affected ActorTask. Note: For
  // transitions to a completed state, the task is removed from the service's
  // internal tracking before the callback is invoked. Consequently, the task
  // will not be discoverable via GetTask() or GetActiveTasks() during this
  // final notification.
  base::CallbackListSubscription AddTaskStateChangedCallback(
      TaskStateChangedCallback callback);

  void NotifyTaskStateChanged(ActorTask& task);

  // Generates a monotonic, profile-scoped identifier for an inline user
  // request attached to an `ActorTask`.
  UserRequestId GenerateNextUserRequestId(base::PassKey<ActorTask>);

  // Notifies subscribers when the visibility of tabs controlled by an active
  // ActorTask changes (when `task.has_visible_tab()` toggles between true and
  // false).
  //
  // Note on scope and visibility semantics:
  // - Scope: This strictly tracks tabs under active control by an ActorTask; it
  //   does not monitor unassociated browser tabs, nor is it triggered by
  //   Picture-in-Picture (PiP) transitions (which are managed per-task via
  //   `ActorTask::SetIsInPip()`).
  // - Definition of "Visible": Evaluates whether any controlled tab's
  //   WebContents reports `content::Visibility::VISIBLE`. A tab partially
  //   occluded by an overlapping window or overlay remains VISIBLE; switching
  //   to another tab transitions the task to not visible.
  //   TODO(crbug.com/540512932): Full window minimization and complete window
  //   occlusion are not yet tracked.
  using TaskVisibilityChangedCallback =
      base::RepeatingCallback<void(ActorTask&)>;
  base::CallbackListSubscription AddTaskVisibilityChangedCallback(
      TaskVisibilityChangedCallback callback);
  void NotifyTaskVisibilityChanged(ActorTask& task);

  using TaskStepProgressChangedCallback =
      base::RepeatingCallback<void(ActorTask&, const std::string&)>;
  base::CallbackListSubscription AddTaskStepProgressChangedCallback(
      TaskStepProgressChangedCallback callback);
  void NotifyTaskStepProgressChanged(ActorTask& task,
                                     const std::string& step_progress);

  // Notifies subscribers when an active `ActorTask`'s controlled surfaces
  // change (a surface is added, removed, promoted to a tab, or becomes
  // `last_actuated_tab_`). Not emitted for per-surface teardown removals
  // performed inside `ActorTask::Stop()`. Subscribers must not synchronously
  // mutate or stop `task`.
  // TODO(b/587942594): Temporary hook; remove once the Glic locality
  // consumer can read surface changes from the task UI model or
  // `ActorFlowDelegate`.
  using TaskSurfacesChangedCallback = base::RepeatingCallback<void(ActorTask&)>;
  base::CallbackListSubscription AddTaskSurfacesChangedCallback(
      TaskSurfacesChangedCallback callback);
  void NotifyTaskSurfacesChanged(ActorTask& task);

  // Returns the acting task for web_contents. Returns nullptr if acting task
  // does not exist.
  const ActorTask* GetActingActorTaskForWebContents(
      content::WebContents* web_contents);

  using CreateActorTabCallback = base::OnceCallback<void(tabs::TabInterface*)>;
  void CreateActorTab(TaskId task_id,
                      bool open_in_background,
                      tabs::TabHandle initiator_tab_handle,
                      SessionID initiator_window_id,
                      CreateActorTabCallback callback);

  // download::AllDownloadItemNotifier::Observer
  void OnDownloadCreated(content::DownloadManager* manager,
                         download::DownloadItem* item) override;

  // Once the profile is initialized, we can get the DownloadManager for the
  // download::AllDownloadItemNotifier::Observer
  void OnProfileInitializationComplete(Profile* profile) override;

  class BackgroundActuationObserver : public base::CheckedObserver {
   public:
    virtual void OnBackgroundTabPrepared(
        tabs::TabInterface* tab,
        const std::string& glic_trigger_message_id) = 0;
    virtual void OnBackgroundSetupFailed(
        const std::string& glic_trigger_message_id) = 0;
  };

  void AddObserver(BackgroundActuationObserver* observer);
  void RemoveObserver(BackgroundActuationObserver* observer);
  void NotifyBackgroundTabReady(tabs::TabInterface* tab,
                                const std::string& glic_trigger_message_id);
  void NotifyBackgroundSetupFailed(const std::string& glic_trigger_message_id);

  using MessageTriggerTaskStoppedCallback =
      base::RepeatingCallback<void(const std::string&)>;
  base::CallbackListSubscription AddMessageTriggerTaskStoppedCallback(
      MessageTriggerTaskStoppedCallback callback);
  void OnMessageTriggerTaskStopped(const std::string& message_id);

  // Adds a pending task for an external trigger (an intent from the Gemini
  // app) that arrives before the FCM message. It has no triggering context ID
  // yet, so it is stored under a placeholder key. It is replaced by the first
  // `AddPendingTask()` call, removed when a task is created, and expires after
  // `timeout`. Calling it again only restarts `timeout`.
  void AddExternalTriggerPendingTask(base::TimeDelta timeout);

  // Returns true if an external trigger pending task is waiting for a task.
  bool HasExternalTriggerPendingTaskForTesting() const;

  // Registers a pending task for the given unique triggering context ID.
  // While pending, the task is preparing resources before an ActorTask is
  // formally created.
  // Note: `triggering_context_id` refers to the same context identifier as
  // `glic_trigger_message_id` and `message_id` on neighboring methods.
  void AddPendingTask(const std::string& triggering_context_id);

  // Like AddPendingTask(), but doesn't notify pending task added observers,
  // so no background tab is prepared. Used when the pending entry only needs
  // to keep the task alive until an ActorTask starts (e.g. a background
  // continuation turn that reuses an existing surface).
  void AddPendingTaskWithoutBackgroundSetup(
      const std::string& triggering_context_id);

  // Removes a pending task (e.g. on cancellation, failure, or handoff).
  void RemovePendingTask(const std::string& triggering_context_id);

  // Returns the count of pending tasks currently preparing resources.
  size_t GetPendingTasksCount() const;

  // Returns true if there is a pending task with the given context ID.
  bool HasPendingTask(const std::string& triggering_context_id) const;

  using PendingTaskCountChangedCallback = base::RepeatingCallback<void(size_t)>;
  base::CallbackListSubscription AddPendingTaskCountChangedCallback(
      PendingTaskCountChangedCallback callback);

  using PendingTaskAddedCallback =
      base::RepeatingCallback<void(const std::string&)>;
  base::CallbackListSubscription AddPendingTaskAddedCallback(
      PendingTaskAddedCallback callback);

  base::WeakPtr<ActorKeyedService> GetWeakPtr();

 private:
  friend class ActorKeyedServiceWithGlicTest;

  // Placeholder key for the external trigger pending task, which has no
  // triggering context ID until the FCM message arrives.
  struct ExternalTriggerToken {
    friend auto operator<=>(const ExternalTriggerToken&,
                            const ExternalTriggerToken&) = default;
  };
  using PendingTaskKey = std::variant<ExternalTriggerToken, std::string>;

  // Returns the `pending_tasks_` key for the external trigger pending task.
  static PendingTaskKey ExternalTriggerKey();

  void AddPendingTaskInternal(const std::string& triggering_context_id,
                              bool notify_task_added);

  TaskId CreateTaskImpl(
      std::unique_ptr<actor::ui::UiEventDispatcher> ui_event_dispatcher,
      const TaskSourceInfo& source_info,
      const EnterprisePolicyChecker* policy_checker,
      actor::ui::ActorUiStateManagerInterface* ui_state_manager,
      ActorTaskOptions options);

  void AssignAgentContainerConfig(
      ActorTask& task,
      const optimization_guide::proto::AgentContainerConfig&
          agent_container_config);

  // The callback used for ExecutorEngine::Act.
  void OnActionsFinished(PerformActionsCallback callback,
                         std::vector<ToolResultWithLatencyInfo> action_results,
                         TabObservationStrategy observation_strategy);

  // Returns the policy checker to evaluate for `task_id`, falling back to a
  // profile-level checker when `task_id` is null or no matching task exists.
  // Returns `nullptr` only if the service has shut down.
  const EnterprisePolicyChecker* GetPolicyCheckerForObservation(TaskId task_id);

  static bool ValidateFetchedTabObservation(
      ActorKeyedService* service,
      TaskId task_id,
      ActorSurfaceHandle actor_surface_handle,
      const page_content_annotations::FetchPageContextResultCallbackArg& result,
      AggregatedJournal::PendingAsyncEntry& pending_journal_entry,
      base::OnceCallback<void(TabObservationResult)>& callback);

  // The jounrnal should be last in destruction order since other things like
  // ActorTask might be using a SafeRef to this object.
  AggregatedJournal journal_;

  void InitializeTraceRecording(const base::FilePath& trace_path);
  void OnTraceFilePathResolved(const base::FilePath& resolved_path);
  void OnTraceFileInitDone(bool success);
  void RemoveExternalTriggerPendingTask();
  void NotifyPendingTaskCountChanged();

  // Serializes journal events to a file when --actor-trace-path is set.
  std::unique_ptr<AggregatedJournalFileSerializer> trace_file_serializer_;

  // download notifier for metrics and the profile observer to help set up the
  // download notifier.
  std::unique_ptr<download::AllDownloadItemNotifier> download_notifier_;
  base::ScopedObservation<Profile, ProfileObserver> profile_observation_{this};

  // Needs to be declared before the tasks, as they will indirectly have a
  // reference to it. This ensures the correct destruction order.
  // Note: This field should not be used directly, use the
  // ActorUiStateManagerInterface* passed in via CreateTaskImpl instead.
  std::unique_ptr<ui::ActorUiStateManager> actor_ui_state_manager_;

  // Declared before `surface_registry_` so the manager outlives the registry
  // that uses it, and before `active_tasks_` so tasks are destroyed before
  // surfaces.
  std::unique_ptr<HeadlessWebContentsManager> headless_web_contents_manager_;
  std::unique_ptr<ActorSurfaceRegistry> surface_registry_;

  // Lists the profile's browser actuation tasks for UI surfaces outside the
  // tab, such as a side panel or notifications. See `GetActorTaskUiModel()`.
  // Declared after `surface_registry_` so the model is destroyed before the
  // registry it observes.
  std::unique_ptr<ActorTaskUiModel> actor_task_ui_model_;

  // For avoiding reentrancy. A temporary set of headless surfaces being
  // destroyed.
  base::flat_set<ActorSurfaceHandle> headless_actor_surfaces_being_destroyed_;

  // Headless surfaces that CreateTaskImpl() created for tasks, keyed by task
  // ID. NotifyTaskStateChanged() destroys a surface when its task completes.
  std::map<TaskId, ScopedHeadlessActorSurface> task_headless_surfaces_;

  // Registered with `TransportService` when `kBrowserActuator` is
  // enabled, and unregistered and destroyed in `Shutdown()` after tasks are
  // cleared.
  std::unique_ptr<ChromeActuationTransportHandlerFactory>
      actuation_transport_handler_factory_;

  std::map<TaskId, std::unique_ptr<ActorTask>> active_tasks_;

  // Tasks that are stopped are deleted asynchronously by being placed into this
  // map and deleted from a posted task. We use this map so that Shutdown() can
  // force synchronous deletion since ActorTask holds references to objects
  // owned by other keyed services which need to be released.
  std::map<TaskId, std::unique_ptr<ActorTask>> pending_delete_tasks_;

  TaskId::Generator next_task_id_;

  base::RepeatingCallbackList<void(ActorTask&)>
      task_visibility_change_callback_list_;

  base::RepeatingCallbackList<void(ActorTask&, const std::string&)>
      task_step_progress_change_callback_list_;

  base::RepeatingCallbackList<void(ActorTask&)>
      task_state_change_callback_list_;

  // TODO(b/587942594): Temporary hook; remove with
  // `AddTaskSurfacesChangedCallback()`.
  base::RepeatingCallbackList<void(ActorTask&)>
      task_surfaces_changed_callback_list_;

  base::ObserverList<BackgroundActuationObserver> observers_;

  base::RepeatingCallbackList<void(const std::string&)>
      message_trigger_task_stopped_callbacks_;

  // Single source of truth for the pending task count.
  base::flat_set<PendingTaskKey> pending_tasks_;
  base::RepeatingCallbackList<void(size_t)>
      pending_task_count_change_callback_list_;
  base::RepeatingCallbackList<void(const std::string&)>
      pending_task_added_callback_list_;
  // Expiry for the `ExternalTriggerToken` entry only. The state itself lives
  // in `pending_tasks_`.
  base::OneShotTimer external_trigger_expiry_;

  // Lazily created profile-level policy checker used for observations without
  // an active task (null or ended/missing `TaskId`) when `GlicKeyedService`
  // does not own one. Destroyed in `Shutdown()`.
  std::unique_ptr<ActorEnterprisePolicyChecker> fallback_policy_checker_;
  bool shut_down_ = false;

  // Owns this.
  raw_ptr<Profile> profile_;

  // Catalog of shared browser tool definitions returned by `tool_registry()`.
  ToolRegistry tool_registry_;

  UserRequestId::Generator user_request_id_generator_;

  base::WeakPtrFactory<ActorKeyedService> weak_ptr_factory_{this};
};

}  // namespace actor
#endif  // CHROME_BROWSER_ACTOR_ACTOR_KEYED_SERVICE_H_
