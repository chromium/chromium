// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_LAUNCHPAD_LAUNCHPAD_SERVICE_H_
#define CHROME_BROWSER_LAUNCHPAD_LAUNCHPAD_SERVICE_H_

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "base/containers/span.h"
#include "base/functional/callback_forward.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/observer_list.h"
#include "base/observer_list_types.h"
#include "base/time/time.h"
#include "chrome/browser/launchpad/launchpad_task.h"
#include "chrome/browser/launchpad/tasks_store.h"
#include "components/keyed_service/core/keyed_service.h"

class BrowserWindowInterface;
class Profile;

namespace personal_context {
struct FetchContextResult;
class PersonalContextService;
}  // namespace personal_context

namespace launchpad {

class LaunchpadService : public KeyedService {
 public:
  class Observer : public base::CheckedObserver {
   public:
    // Invoked when tasks in the store change (e.g., when generation completes
    // or a task's status is updated).
    virtual void OnTasksChanged(base::span<const LaunchpadTask> tasks) = 0;
    virtual void OnTasksGenerationStateChanged(
        const TasksGenerationMetadata& metadata) = 0;
  };

  LaunchpadService(
      Profile* profile,
      personal_context::PersonalContextService* personal_context_service);

  LaunchpadService(const LaunchpadService&) = delete;
  LaunchpadService& operator=(const LaunchpadService&) = delete;
  ~LaunchpadService() override;

  // KeyedService:
  void Shutdown() override;

  void AddObserver(Observer* observer);
  void RemoveObserver(Observer* observer);

  using GenerateTasksCallback = base::OnceCallback<void(
      const std::optional<std::vector<LaunchpadTask>>&)>;
  using GetAllTasksWithMetadataCallback =
      base::OnceCallback<void(const std::vector<LaunchpadTask>&,
                              const TasksGenerationMetadata&)>;

  // Generates tasks, saves them in `tasks_store_`, and invokes `callback` on
  // completion (whether successful or not), unless `LaunchpadService` is shut
  // down or destroyed first.
  // While the UI normally disables generation buttons during an active request,
  // concurrent calls coalesce onto the in-flight request and receive its result
  // to handle edge cases (e.g. multiple open surfaces, IPC state races, or
  // non-UI callers) without issuing duplicate fetches.
  void GenerateTasks(GenerateTasksCallback callback);

  // Returns true if a task generation request is currently in flight.
  bool IsGeneratingTasks() const;

  // Returns the current generation state, last server generation timestamp, and
  // error status for Launchpad tasks.
  const TasksGenerationMetadata& GetGenerationMetadata() const;

  // Retrieves tasks currently stored in `tasks_store_`, filtering out any
  // active tasks whose deadline has locally expired. Callbacks are dropped
  // without invocation if `LaunchpadService` is shut down first.
  // TODO(b/586300169): Read from server cache when implemented.
  void GetAllTasks(TasksStore::GetAllTasksCallback callback);

  // Same as `GetAllTasks()`, but also supplies the generation metadata read at
  // completion time.
  void GetAllTasksWithMetadata(GetAllTasksWithMetadataCallback callback);

  // Updates the status of the task identified by `task_id` in `tasks_store_`,
  // notifies observers via `OnTasksChanged()` if the status changed, and
  // invokes `callback` with whether the update succeeded (returning `false`
  // when `task_id` is empty, not found, generation is in flight, during an
  // `OnTasksChanged()` notification, or after `Shutdown()`).
  void UpdateTaskStatus(const std::string& task_id,
                        LaunchpadTask::Status status,
                        TasksStore::OperationCallback callback);

  // Invokes Glic with auto-submit in actuation (AutoBrowse) mode to execute
  // `prompt` in `browser_window`. Returns true if the invocation was
  // dispatched, or false if `prompt` is empty or Glic is unavailable.
  bool RunTask(const std::string& prompt,
               BrowserWindowInterface* browser_window);

  // Returns true if Glic Actor can act on the web for `profile`.
  static bool CanActOnWeb(Profile* profile);

 private:
  enum class RequestState {
    kIdle,
    kGenerating,
    kShutDown,
  };

  // Handles the async response from `GenerateTasks()`.
  void OnTasksGenerated(base::ScopedClosureRunner dropped_cleanup,
                        personal_context::FetchContextResult result);

  // Completes `GenerateTasks()` after newly generated tasks are stored.
  void OnGeneratedTasksStored(std::optional<base::Time> last_generation_time,
                              std::vector<LaunchpadTask> stored_tasks);

  // Clears generation state, notifies observers, and resolves pending
  // `GenerateTasks()` callbacks with `result`.
  void CompleteTaskGeneration(std::optional<std::vector<LaunchpadTask>> result,
                              std::optional<base::Time> last_generation_time);

  // Handles completion of a local cache status mutation and refreshes
  // observers when the status changed.
  void OnTaskStatusUpdated(TasksStore::OperationCallback callback,
                           TasksStore::UpdateStatusResult result);
  void OnTasksRetrievedAfterStatusUpdate(
      TasksStore::OperationCallback callback,
      std::vector<LaunchpadTask> stored_tasks);

  // Notifies observers of updated `generation_metadata_` while
  // `generation_state_epoch_` matches `expected_epoch`. Returns false if `this`
  // was shut down or destroyed during notification.
  [[nodiscard]] bool NotifyGenerationStateChanged(uint64_t expected_epoch);

  // Notifies observers of updated `tasks` while guarding `UpdateTaskStatus()`
  // against reentrancy. Returns false if `this` was shut down or destroyed
  // during notification.
  [[nodiscard]] bool NotifyTasksChanged(base::span<const LaunchpadTask> tasks);

  const raw_ref<Profile> profile_;
  const raw_ref<personal_context::PersonalContextService>
      personal_context_service_;

  TasksStore tasks_store_;

  // Tracks whether a generation request is in flight, the last server
  // generation timestamp, and whether the last attempt failed.
  TasksGenerationMetadata generation_metadata_;

  // Callbacks waiting on the currently in-flight `GenerateTasks()` request.
  // Coalesces edge-case concurrent calls (e.g. across multiple open UI
  // surfaces or IPC races before the UI disables the button) onto one fetch.
  std::vector<GenerateTasksCallback> pending_generate_callbacks_;

  // Reentrant: observers may call `GenerateTasks()` or `GetAllTasks()` from
  // `OnTasksChanged()`.
  base::ReentrantObserverList<Observer, /*check_empty=*/true> observers_;

  RequestState request_state_ = RequestState::kIdle;
  uint64_t generation_state_epoch_ = 0;
  uint64_t tasks_epoch_ = 0;
  bool is_notifying_tasks_ = false;

  base::WeakPtrFactory<LaunchpadService> weak_factory_{this};
};

}  // namespace launchpad

#endif  // CHROME_BROWSER_LAUNCHPAD_LAUNCHPAD_SERVICE_H_
