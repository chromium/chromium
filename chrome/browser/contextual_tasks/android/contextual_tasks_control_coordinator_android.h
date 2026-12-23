// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_CONTEXTUAL_TASKS_ANDROID_CONTEXTUAL_TASKS_CONTROL_COORDINATOR_ANDROID_H_
#define CHROME_BROWSER_CONTEXTUAL_TASKS_ANDROID_CONTEXTUAL_TASKS_CONTROL_COORDINATOR_ANDROID_H_

#include "base/scoped_observation.h"
#include "base/uuid.h"
#include "chrome/browser/contextual_tasks/jni_headers/ContextualTasksControlCoordinator_shared_jni.h"
#include "chrome/browser/profiles/profile.h"
#include "components/contextual_tasks/public/contextual_tasks_service.h"
#include "third_party/jni_zero/jni_zero.h"

namespace contextual_tasks {

class ContextualTasksControlCoordinatorAndroid
    : public ContextualTasksService::Observer {
 public:
  ContextualTasksControlCoordinatorAndroid(
      jni_zero::JavaRef<JContextualTasksControlCoordinator> obj,
      Profile* profile);
  ~ContextualTasksControlCoordinatorAndroid() override;

  ContextualTasksControlCoordinatorAndroid(
      const ContextualTasksControlCoordinatorAndroid&) = delete;
  ContextualTasksControlCoordinatorAndroid& operator=(
      const ContextualTasksControlCoordinatorAndroid&) = delete;

  // ContextualTasksService::Observer implementation.
  void OnTaskAdded(const ContextualTask& task,
                   ContextualTasksService::TriggerSource source) override;
  void OnTaskUpdated(const ContextualTask& task,
                     ContextualTasksService::TriggerSource source) override;
  void OnTaskRemoved(const base::Uuid& task_id,
                     ContextualTasksService::TriggerSource source) override;
  void OnWillBeDestroyed() override;

 private:
  jni_zero::ScopedJavaGlobalRef<JContextualTasksControlCoordinator> java_obj_;
  base::ScopedObservation<ContextualTasksService,
                          ContextualTasksService::Observer>
      scoped_observation_{this};
};

}  // namespace contextual_tasks

#endif  // CHROME_BROWSER_CONTEXTUAL_TASKS_ANDROID_CONTEXTUAL_TASKS_CONTROL_COORDINATOR_ANDROID_H_
