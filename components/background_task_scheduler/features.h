// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_BACKGROUND_TASK_SCHEDULER_FEATURES_H_
#define COMPONENTS_BACKGROUND_TASK_SCHEDULER_FEATURES_H_

#include "base/feature_list.h"

namespace background_task {

// Runs fire-and-forget BackgroundTaskScheduler.schedule() and cancel()
// Binder IPC calls on a serial background sequence instead of the UI thread.
BASE_DECLARE_FEATURE(kBackgroundTaskSchedulerAsyncIpc);

}  // namespace background_task

#endif  // COMPONENTS_BACKGROUND_TASK_SCHEDULER_FEATURES_H_
