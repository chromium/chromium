// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TASK_MANAGER_ANDROID_TASK_MANAGER_OBSERVER_ANDROID_H_
#define CHROME_BROWSER_TASK_MANAGER_ANDROID_TASK_MANAGER_OBSERVER_ANDROID_H_

#include <stdint.h>

#include <vector>

#include "chrome/browser/task_manager/internal/android/jni/TaskManagerObserver_shared_jni.h"
#include "components/task_manager/task_manager_observer.h"
#include "third_party/jni_zero/jni_zero.h"

namespace task_manager {

using TaskId = int64_t;
using TaskIdList = std::vector<TaskId>;

class TaskManagerObserverAndroid : public TaskManagerObserver {
 public:
  TaskManagerObserverAndroid(jni_zero::JavaRef<JTaskManagerObserver> obj,
                             int refresh_time_millis,
                             task_manager::RefreshType resource_flags);
  ~TaskManagerObserverAndroid() override;

  void OnTaskAdded(TaskId id) override;
  void OnTaskToBeRemoved(TaskId id) override;
  void OnTasksRefreshed(const TaskIdList& task_ids) override;
  void OnTasksRefreshedWithBackgroundCalculations(
      const TaskIdList& task_ids) override;
  void OnTaskUnresponsive(TaskId id) override;

  jni_zero::ScopedJavaGlobalRef<JTaskManagerObserver> java_object_;
};

}  // namespace task_manager

#endif  // CHROME_BROWSER_TASK_MANAGER_ANDROID_TASK_MANAGER_OBSERVER_ANDROID_H_
