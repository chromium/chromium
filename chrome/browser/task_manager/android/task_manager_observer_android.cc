// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/task_manager/android/task_manager_observer_android.h"

#include "base/android/jni_array.h"
#include "base/time/time.h"
#include "chrome/browser/task_manager/internal/android/jni/TaskManagerObserver_jni.h"
#include "components/task_manager/task_manager_interface.h"
#include "components/task_manager/task_manager_observer.h"
#include "third_party/jni_zero/jni_zero.h"

namespace task_manager {

TaskManagerObserverAndroid::TaskManagerObserverAndroid(
    jni_zero::JavaRef<JTaskManagerObserver> obj,
    int refresh_time_millis,
    task_manager::RefreshType resources_flags)
    : TaskManagerObserver(base::Milliseconds(refresh_time_millis),
                          resources_flags),
      java_object_(obj) {
  TaskManagerInterface::GetTaskManager()->AddObserver(this);
}

TaskManagerObserverAndroid::~TaskManagerObserverAndroid() {
  TaskManagerInterface::GetTaskManager()->RemoveObserver(this);
}

void TaskManagerObserverAndroid::OnTaskAdded(TaskId id) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_object_->onTaskAdded(env, id);
}

void TaskManagerObserverAndroid::OnTaskToBeRemoved(TaskId id) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_object_->onTaskToBeRemoved(env, id);
}

void TaskManagerObserverAndroid::OnTasksRefreshed(const TaskIdList& task_ids) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_object_->onTasksRefreshed(env,
                                 base::android::ToJavaLongArray(env, task_ids));
}

void TaskManagerObserverAndroid::OnTasksRefreshedWithBackgroundCalculations(
    const TaskIdList& task_ids) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_object_->onTasksRefreshedWithBackgroundCalculations(
      env, base::android::ToJavaLongArray(env, task_ids));
}

void TaskManagerObserverAndroid::OnTaskUnresponsive(TaskId id) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_object_->onTaskUnresponsive(env, id);
}

}  // namespace task_manager

DEFINE_JNI(TaskManagerObserver)
