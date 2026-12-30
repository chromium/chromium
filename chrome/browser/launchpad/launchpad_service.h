// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_LAUNCHPAD_LAUNCHPAD_SERVICE_H_
#define CHROME_BROWSER_LAUNCHPAD_LAUNCHPAD_SERVICE_H_

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/containers/lru_cache.h"
#include "base/containers/span.h"
#include "base/functional/callback_forward.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/observer_list.h"
#include "base/observer_list_types.h"
#include "base/scoped_observation.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/timer/wall_clock_timer.h"
#include "chrome/browser/launchpad/launchpad_task.h"
#include "chrome/browser/launchpad/tasks_store.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "google_apis/gaia/core_account_id.h"
#include "net/base/backoff_entry.h"

class BrowserWindowInterface;
class Profile;

namespace personal_context {
struct FetchContextResult;
struct MutateContextResult;
class PersonalContextService;
}  // namespace personal_context

namespace signin {
class PersistentRepeatingTimer;
}  // namespace signin

namespace launchpad {

class LaunchpadService : public KeyedService,
                         public signin::IdentityManager::Observer {
 public:
  class Observer : public base::CheckedObserver {
   public:
    // Invoked when tasks in `tasks_store_` change (after manual or background
    // task generation, server-side fetch, task status update, or account
    // reset).
    virtual void OnTasksChanged(base::span<const LaunchpadTask> tasks) = 0;
    virtual void OnTasksGenerationStateChanged(
        const TasksGenerationMetadata& metadata) = 0;
    // Invoked when cached task feedback changes (via `SetTaskFeedback()`,
    // `DeleteTaskFeedback()`, or clearing feedback via `ClearTaskFeedbacks()`
    // / task regeneration).
    virtual void OnTaskFeedbacksChanged(
        base::span<const TaskFeedback> feedbacks) = 0;
  };

  LaunchpadService(
      Profile* profile,
      personal_context::PersonalContextService* personal_context_service,
      signin::IdentityManager* identity_manager);

  LaunchpadService(const LaunchpadService&) = delete;
  LaunchpadService& operator=(const LaunchpadService&) = delete;
  ~LaunchpadService() override;

  // KeyedService:
  void Shutdown() override;

  void AddObserver(Observer* observer);
  void RemoveObserver(Observer* observer);

  using GenerateTasksCallback = base::OnceCallback<void(
      const std::optional<std::vector<LaunchpadTask>>&)>;
  // TODO(crbug.com/597081630): Pass `std::vector<LaunchpadTask>` by value so
  // callers like `LaunchpadPageHandler` can filter and label tasks in-place
  // without copying.
  using GetAllTasksWithMetadataCallback =
      base::OnceCallback<void(const std::vector<LaunchpadTask>&,
                              const TasksGenerationMetadata&)>;

  // Generates tasks on explicit user request, saves them in `tasks_store_`, and
  // invokes `callback` on completion (or with `std::nullopt` if reset by an
  // account change), unless `LaunchpadService` is shut down or destroyed first.
  // Concurrent manual calls coalesce onto the in-flight manual request, and an
  // in-flight background request (including one waiting on a backoff retry) is
  // promoted to a manual one, without issuing duplicate fetches.
  void GenerateTasks(GenerateTasksCallback callback);

  // Returns true if a user-initiated or background task generation request is
  // currently in flight (matching `TasksGenerationMetadata::is_generating`).
  bool IsGeneratingTasks() const;

  // Returns true if a client-side background task generation attempt (including
  // backoff retry waits) is currently active.
  bool IsBackgroundGenerationInFlightForTesting() const;

  // Returns the current generation state, last server generation timestamp, and
  // error status for Launchpad task generation.
  const TasksGenerationMetadata& GetGenerationMetadata() const;

  // Retrieves the user's tasks, filtering out any active tasks whose deadline
  // has locally expired. When `features::kEnableFetchTasksCooldown` is enabled
  // and either no fetch has occurred yet or at least
  // `features::kFetchTasksCooldown` has elapsed since the last successful fetch
  // or manual generation, fetches tasks from server-side storage and updates
  // `tasks_store_`. Otherwise, returns cached tasks from `tasks_store_`.
  // While manual or background generation is in flight, returns cached tasks
  // without issuing a fetch.
  // Callbacks are dropped without invocation if `LaunchpadService` is shut down
  // or destroyed before completion.
  void GetAllTasks(TasksStore::GetAllTasksCallback callback);

  // Same as `GetAllTasks()`, but also supplies the generation metadata read at
  // completion time so callers receive metadata consistent with the returned
  // tasks if `GenerateTasks()` supersedes an async fetch.
  void GetAllTasksWithMetadata(GetAllTasksWithMetadataCallback callback);

  // Updates the status of the task identified by `task_id` in `tasks_store_`,
  // notifies observers via `OnTasksChanged()` if the status changed, and
  // persists the mutation to Context Memory Service via
  // `PersonalContextService::MutateContext()`. If another status mutation for
  // `task_id` is already in flight, applies the latest status locally and
  // coalesces the follow-up CMS mutation so writes for the same task execute in
  // order and the user's last action wins; callbacks for coalesced follow-up
  // updates share the outcome of that coalesced mutation (resolving `true`
  // without an RPC if the final desired status already matches the last
  // server-confirmed status).
  //
  // Rolls back to the last server-confirmed status and notifies observers again
  // if the final server mutation fails (unless superseded by a fresh task fetch
  // or generation), then invokes `callback` with whether the update succeeded
  // (returning `false` when `task_id` is empty, not found, during an
  // `OnTasksChanged()` notification, after `Shutdown()`, or if
  // `LaunchpadService` resets for an account change while the mutation is in
  // flight, and dropping `callback` if `LaunchpadService` is shut down or
  // destroyed while the mutation is in flight).
  //
  // Status updates are allowed while a generation or fetch is in flight; if a
  // fresh server task set replaces `tasks_store_` before the CMS mutation
  // finishes, the in-flight CMS write (and any coalesced follow-up) still
  // completes without rolling back the newer task set on failure.
  void UpdateTaskStatus(std::string_view task_id,
                        LaunchpadTask::Status status,
                        TasksStore::OperationCallback callback);

  // Stores or updates feedback for `task_id` in the in-memory cache and
  // notifies observers. Returns false if `task_id` is empty or
  // `LaunchpadService` has been shut down.
  bool SetTaskFeedback(std::string_view task_id, bool liked);

  // Deletes feedback for `task_id` from the in-memory cache, if present, and
  // notifies observers if an entry was removed. Succeeds as an idempotent
  // no-op when `task_id` is absent. Returns false if `task_id` is empty or
  // `LaunchpadService` has been shut down.
  bool DeleteTaskFeedback(std::string_view task_id);

  // Clears all cached task feedback items and notifies observers if any items
  // were cleared while the service is not shut down.
  void ClearTaskFeedbacks();

  // Returns all cached task feedback items from most-recently-used to
  // least-recently-used.
  std::vector<TaskFeedback> GetTaskFeedbacks() const;

  // Invokes Glic with auto-submit in actuation (AutoBrowse) mode to execute
  // `prompt` in `browser_window`. Returns true if the invocation was
  // dispatched, or false if `prompt` is empty or Glic is unavailable.
  bool RunTask(const std::string& prompt,
               BrowserWindowInterface* browser_window);

  // Returns true if Glic Actor can act on the web for `profile`.
  static bool CanActOnWeb(Profile* profile);

  // signin::IdentityManager::Observer:
  void OnPrimaryAccountChanged(
      const signin::PrimaryAccountChangeEvent& event_details) override;
  void OnRefreshTokensLoaded() override;
  void OnErrorStateOfRefreshTokenUpdatedForAccount(
      const CoreAccountInfo& account_info,
      const GoogleServiceAuthError& error,
      signin_metrics::SourceForRefreshTokenOperation token_operation_source)
      override;

 private:
  enum class RequestState {
    kIdle,
    kWaitingForRefreshTokens,
    kFetching,
    kGenerating,
    kBackgroundGenerating,
    kShutDown,
  };

  // Per-task state while a status mutation RPC is in flight. Serializes CMS
  // writes per task while coalescing rapid successive updates into the latest
  // desired status.
  struct InFlightTaskMutation {
    InFlightTaskMutation(LaunchpadTask::Status confirmed_status,
                         uint64_t task_set_epoch);
    InFlightTaskMutation(InFlightTaskMutation&&) noexcept;
    InFlightTaskMutation& operator=(InFlightTaskMutation&&) noexcept;
    ~InFlightTaskMutation();

    LaunchpadTask::Status confirmed_status;
    uint64_t task_set_epoch = 0;
    uint64_t active_task_set_epoch = 0;
    std::vector<TasksStore::OperationCallback> active_callbacks;
    std::optional<LaunchpadTask::Status> pending_status;
    std::vector<TasksStore::OperationCallback> pending_callbacks;
  };

  // Returns true if a primary account is signed in with refresh tokens loaded.
  bool HasPrimaryAccountWithRefreshTokens() const;

  // Creates and starts `background_generation_timer_` when background
  // generation is enabled and a primary account has loaded refresh tokens.
  void EnsureBackgroundGenerationTimerStarted();

  // Records `base::Time::Now()` as the last generation time and restarts
  // `background_generation_timer_` so the full interval restarts after a
  // successful manual generation.
  void ResetBackgroundGenerationTimerToNow();

  // Triggered by `background_generation_timer_` to refresh tasks.
  void OnBackgroundGenerationTimerTriggered();

  // Starts a client-side background task generation run, setting
  // `generation_metadata_.is_generating` so surfaces disable task controls.
  // Defers until `kIdle` if a read fetch or manual generation is active.
  // Clears `pending_background_generation_` once the run starts.
  void StartBackgroundTaskGeneration();

  // Posts `StartBackgroundTaskGeneration()` if a deferred background run is
  // pending and `LaunchpadService` is `kIdle`. The run stays pending until the
  // posted task starts it.
  void MaybeRunPendingBackgroundGeneration();

  // Synchronizes `active_primary_account_id_` with `IdentityManager` and resets
  // cached state if the primary account changed or cleared.
  void SyncWithPrimaryAccount();

  // Dispatches a `FetchContext(FETCH_MODE_FORCE_REGENERATE)` call for manual or
  // background generation with `features::kTaskGenerationTimeout`.
  void ExecuteGenerateTasksFetch();

  // Dispatches a `FetchContext(FETCH_MODE_CACHE_OR_GENERATE)` call for
  // `GetAllTasks()`.
  void ExecuteFetchTasks();

  // Returns true if tasks should be fetched from server-side storage on a read.
  bool ShouldFetchTasks() const;

  // Handles the async response from manual or background task generation.
  void OnTasksGenerated(base::ScopedClosureRunner dropped_cleanup,
                        personal_context::FetchContextResult result);

  // Handles the async response from `GetAllTasks()`'s server-side fetch.
  void OnTasksFetched(base::ScopedClosureRunner dropped_cleanup,
                      personal_context::FetchContextResult result);

  // Transitions `kFetching` or `kWaitingForRefreshTokens` back to `kIdle`,
  // invalidates `fetch_weak_factory_`, and returns `pending_fetch_callbacks_`.
  std::vector<TasksStore::GetAllTasksCallback> TakePendingFetchCallbacks();

  // Invalidates the active fetch guard, optionally marks
  // `generation_metadata_.has_error` when `mark_error` is true, and resolves
  // `pending_fetch_callbacks_` from `tasks_store_` (used on fetch failure,
  // parse error, dropped `FetchContext()` reply callback, or defensive
  // refresh-token fallback).
  void ResolvePendingFetchFromCache(bool mark_error);

  // Parses `result`, updates `last_fetch_time_`, replaces `tasks_store_`, and
  // writes the server-reported generation timestamp to
  // `out_last_generation_time` on success. Returns true if the tasks were
  // updated.
  bool UpdateTasksFromResult(
      const personal_context::FetchContextResult& result,
      std::optional<base::Time>* out_last_generation_time);

  // Completes manual or background generation after newly generated tasks are
  // stored.
  void OnGeneratedTasksStored(std::optional<base::Time> last_generation_time,
                              std::vector<LaunchpadTask> stored_tasks);

  // Completes manual or background generation based on `request_state_` at
  // completion time: clears generation state, updates `last_generation_time`
  // on success, notifies observers (and clears feedback cache on success), and
  // resolves pending `GenerateTasks()` and any superseded `GetAllTasks()`
  // callbacks. Sets `has_error` to `true` on failure.
  void CompleteTaskGeneration(std::optional<std::vector<LaunchpadTask>> result,
                              std::optional<base::Time> last_generation_time);

  // Notifies observers and resolves pending fetch callbacks after
  // server-fetched tasks are stored.
  void OnFetchedTasksStored(std::optional<base::Time> last_generation_time,
                            std::vector<LaunchpadTask> stored_tasks);

  // Bumps epochs, stops timers, invalidates in-flight request weak pointers,
  // and clears background generation state and task feedback without notifying
  // observers. Shared by `Shutdown()` and `ResetForAccountChange()`.
  void CancelInFlightRequestsAndTimers();

  // Cancels any in-flight generation, read, and status mutation requests and
  // clears cached tasks, task feedback, pacing prefs, and metadata when the
  // primary account changes or signs out.
  void ResetForAccountChange();

  // Handles a local `tasks_store_` status update, notifies observers, and
  // dispatches or queues the CMS mutation.
  void OnTaskStatusUpdated(
      std::string task_id,
      LaunchpadTask::Status status,
      TasksStore::OperationCallback callback,
      std::optional<LaunchpadTask::Status> previous_status);

  // Consumes `pending_status` for `task_id` and dispatches a CMS status
  // mutation RPC (or completes without an RPC if `pending_status` already
  // matches `confirmed_status`).
  void SendPendingTaskStatusMutation(std::string task_id);

  // Handles the async response from `PersonalContextService::MutateContext()`,
  // dispatching any coalesced follow-up update or rolling back on failure.
  void OnTaskStatusMutated(base::ScopedClosureRunner dropped_cleanup,
                           std::string task_id,
                           LaunchpadTask::Status attempted_status,
                           personal_context::MutateContextResult result);

  // Cleans up and rolls back `task_id` if `MutateContext()` drops its reply
  // callback without invoking it while `LaunchpadService` is still alive.
  void OnTaskStatusMutationDropped(std::string task_id);

  // Merges any remaining pending callbacks for `it`, erases the in-flight
  // entry, and rolls `task_id` back to its last confirmed status in
  // `tasks_store_` before failing `callbacks`.
  void FailAndRollbackTaskMutation(
      base::flat_map<std::string, InFlightTaskMutation>::iterator it,
      std::string_view task_id,
      std::vector<TasksStore::OperationCallback> callbacks);

  // Completes `FailAndRollbackTaskMutation()` after `tasks_store_` updates.
  void OnTaskStatusRolledBack(
      LaunchpadTask::Status target_status,
      std::vector<TasksStore::OperationCallback> callbacks,
      std::optional<LaunchpadTask::Status> previous_status);

  // Filters expired tasks, notifies observers, and runs `on_notified` unless
  // `LaunchpadService` was shut down or destroyed during notification.
  void OnTasksRetrievedAfterStatusUpdate(
      base::OnceClosure on_notified,
      std::vector<LaunchpadTask> stored_tasks);

  // Notifies observers of updated `generation_metadata_` while
  // `generation_state_epoch_` matches `expected_epoch`. Returns false if `this`
  // was shut down or destroyed during notification.
  [[nodiscard]] bool NotifyGenerationStateChanged(uint64_t expected_epoch);

  // Notifies observers of updated `tasks` while guarding `UpdateTaskStatus()`
  // against reentrancy. Returns false if `this` was shut down or destroyed
  // during notification.
  [[nodiscard]] bool NotifyTasksChanged(base::span<const LaunchpadTask> tasks);

  // Notifies observers of updated `task_feedback_cache_` while
  // `feedbacks_epoch_` matches `expected_epoch` and `LaunchpadService` has not
  // been shut down. Returns false if `this` was shut down or destroyed during
  // notification.
  [[nodiscard]] bool NotifyTaskFeedbacksChanged(uint64_t expected_epoch);

  // Arms or stops `deadline_timer_` for the earliest upcoming deadline
  // expiration across active tasks while observers are attached.
  void FilterExpiredAndScheduleDeadlineTimer(std::vector<LaunchpadTask>& tasks);
  void ScheduleDeadlineTimer();
  void ScheduleDeadlineTimerForTasks(base::span<const LaunchpadTask> tasks,
                                     base::Time now);
  void OnDeadlineTimerFired();
  void OnTasksRetrievedForTimerFire(uint64_t expected_epoch,
                                    std::vector<LaunchpadTask> stored_tasks);
  void RunFilteredTaskCallback(TasksStore::GetAllTasksCallback callback,
                               std::vector<LaunchpadTask> tasks);
  void RunFetchCallbacks(std::vector<TasksStore::GetAllTasksCallback> callbacks,
                         std::vector<LaunchpadTask> result);

  const raw_ref<Profile> profile_;
  const raw_ref<personal_context::PersonalContextService>
      personal_context_service_;
  const raw_ref<signin::IdentityManager> identity_manager_;

  base::ScopedObservation<signin::IdentityManager,
                          signin::IdentityManager::Observer>
      identity_manager_observation_{this};

  TasksStore tasks_store_;

  // In-memory storage for feedback on Launchpad tasks. The key is the task ID
  // and the value is whether the task was liked (`true`) or disliked (`false`).
  // Cleared on task regeneration.
  base::LRUCache<std::string, bool, std::less<>> task_feedback_cache_;

  // Per-task status mutations currently syncing to CMS.
  base::flat_map<std::string, InFlightTaskMutation> in_flight_status_mutations_;

  // Tracks whether a manual or background generation request is in flight, the
  // last server generation timestamp, and whether the last fetch or generation
  // attempt failed.
  TasksGenerationMetadata generation_metadata_;

  // Callbacks waiting on the currently in-flight `GenerateTasks()` request.
  // Coalesces edge-case concurrent calls (e.g. across multiple open UI
  // surfaces or IPC races before the UI disables the button) onto one fetch.
  std::vector<GenerateTasksCallback> pending_generate_callbacks_;

  // Callbacks waiting on the currently in-flight `GetAllTasks()` server fetch.
  std::vector<TasksStore::GetAllTasksCallback> pending_fetch_callbacks_;

  // Reentrant: observers may call `GenerateTasks()` or `GetAllTasks()` from
  // `OnTasksChanged()`.
  base::ReentrantObserverList<Observer, /*check_empty=*/true> observers_;

  // Timestamp of the last successful fetch (either manual generation,
  // background generation, or server-side fetch), used to enforce
  // `features::kFetchTasksCooldown`.
  base::TimeTicks last_fetch_time_;

  RequestState request_state_ = RequestState::kIdle;
  uint64_t generation_state_epoch_ = 0;
  uint64_t tasks_epoch_ = 0;
  // Incremented only when `UpdateTasksFromResult()` replaces `tasks_store_`
  // with a fresh server task set, so in-flight status mutations from an older
  // task set know not to roll back the newer `tasks_store_` on failure.
  uint64_t task_set_epoch_ = 0;
  uint64_t feedbacks_epoch_ = 0;
  bool is_notifying_tasks_ = false;
  base::WallClockTimer deadline_timer_;
  base::Time next_deadline_expiration_;

  bool pending_background_generation_ = false;
  bool last_background_generation_failed_due_to_auth_ = false;

  const net::BackoffEntry::Policy background_generation_backoff_policy_;
  CoreAccountId active_primary_account_id_;

  // Tracks transient-error retries for the active background generation run.
  // Reset when each run starts.
  net::BackoffEntry background_generation_backoff_{
      &background_generation_backoff_policy_};

  // Delays background generation retry attempts on transient errors.
  base::OneShotTimer background_generation_retry_timer_;

  // Persistent wall-clock timer that triggers periodic client-side background
  // generation across restarts and system suspend when
  // `features::kBackgroundTaskGeneration` is enabled.
  std::unique_ptr<signin::PersistentRepeatingTimer>
      background_generation_timer_;

  base::WeakPtrFactory<LaunchpadService> background_generation_weak_factory_{
      this};
  // Guards the in-flight manual or background generation request.
  base::WeakPtrFactory<LaunchpadService> generation_weak_factory_{this};
  base::WeakPtrFactory<LaunchpadService> fetch_weak_factory_{this};
  // Invalidated on primary account changes or `Shutdown()` so stale status
  // mutation callbacks are dropped across account resets and destruction.
  base::WeakPtrFactory<LaunchpadService> mutation_weak_factory_{this};
  base::WeakPtrFactory<LaunchpadService> weak_factory_{this};
};

}  // namespace launchpad

#endif  // CHROME_BROWSER_LAUNCHPAD_LAUNCHPAD_SERVICE_H_
