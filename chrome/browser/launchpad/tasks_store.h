// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_LAUNCHPAD_TASKS_STORE_H_
#define CHROME_BROWSER_LAUNCHPAD_TASKS_STORE_H_

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/lru_cache.h"
#include "base/containers/span.h"
#include "base/functional/callback_forward.h"
#include "chrome/browser/launchpad/launchpad_task.h"

namespace launchpad {

// In-memory store for `LaunchpadTask` items backed by `base::LRUCache`.
class TasksStore {
 public:
  using OperationCallback = base::OnceCallback<void(bool success)>;
  using UpdateStatusCallback = base::OnceCallback<void(
      std::optional<LaunchpadTask::Status> previous_status)>;
  using GetAllTasksCallback =
      base::OnceCallback<void(std::vector<LaunchpadTask>)>;

  TasksStore();
  TasksStore(const TasksStore&) = delete;
  TasksStore& operator=(const TasksStore&) = delete;
  ~TasksStore();

  // Adds or replaces multiple tasks in the store, preserving the order of
  // `tasks` from most-recently-used to least-recently-used. Tasks with an
  // empty `id` are ignored.
  void AddAllTasks(base::span<const LaunchpadTask> tasks,
                   OperationCallback callback);

  // Updates the status of the task with `task_id` in the store without
  // changing its LRU order. Invokes `callback` with the task's prior status
  // (which equals `status` if unchanged), or `std::nullopt` if `task_id` is
  // empty or not in the store.
  void UpdateTaskStatus(std::string_view task_id,
                        LaunchpadTask::Status status,
                        UpdateStatusCallback callback);

  // Clears all tasks from the store.
  void Clear(base::OnceClosure callback);

  // Retrieves all tasks currently stored in the store from most-recently-used
  // to least-recently-used.
  void GetAllTasks(GetAllTasksCallback callback) const;

 private:
  base::LRUCache<std::string, LaunchpadTask, std::less<>> entries_;
};

}  // namespace launchpad

#endif  // CHROME_BROWSER_LAUNCHPAD_TASKS_STORE_H_
