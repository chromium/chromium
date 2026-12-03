// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/quic/quic_task_runner.h"

#include "base/feature_list.h"
#include "base/task/single_thread_task_runner.h"
#include "net/base/features.h"
#include "net/base/scheduler/task_runner.h"

namespace net {

const scoped_refptr<base::SingleThreadTaskRunner>& GetQuicTaskRunner(
    RequestPriority priority) {
  if (base::FeatureList::IsEnabled(features::kNetTaskSchedulerQuic)) {
    return GetTaskRunner(priority);
  }
  return base::SingleThreadTaskRunner::GetCurrentDefault();
}

}  // namespace net
