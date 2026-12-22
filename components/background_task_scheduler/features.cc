// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/background_task_scheduler/features.h"

#include "base/feature_list.h"

namespace background_task {

BASE_FEATURE(kBackgroundTaskSchedulerAsyncIpc,
             base::FEATURE_DISABLED_BY_DEFAULT);

}  // namespace background_task
