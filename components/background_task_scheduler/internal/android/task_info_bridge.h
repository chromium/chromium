// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_BACKGROUND_TASK_SCHEDULER_INTERNAL_ANDROID_TASK_INFO_BRIDGE_H_
#define COMPONENTS_BACKGROUND_TASK_SCHEDULER_INTERNAL_ANDROID_TASK_INFO_BRIDGE_H_

#include "components/background_task_scheduler/internal/jni_headers/TaskInfoBridge_shared_jni.h"
#include "components/background_task_scheduler/task_info.h"
#include "third_party/jni_zero/jni_zero.h"

namespace background_task {

// Helper class to convert TaskInfo params to Java.
class TaskInfoBridge {
 public:
  static jni_zero::ScopedJavaLocalRef<JTaskInfo> CreateTaskInfo(
      JNIEnv* env,
      const TaskInfo& task_info);
};

}  // namespace background_task

#endif  // COMPONENTS_BACKGROUND_TASK_SCHEDULER_INTERNAL_ANDROID_TASK_INFO_BRIDGE_H_
