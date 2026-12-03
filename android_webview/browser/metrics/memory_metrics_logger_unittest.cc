// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "android_webview/browser/metrics/memory_metrics_logger.h"

#include <memory>

#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace metrics {

// Verifies that destroying MemoryMetricsLogger before the initial background
// task runs prevents scheduling a delayed memory log task.
TEST(MemoryMetricsLoggerTest, DestroyPreventsSchedulingDelayedTask) {
  base::test::TaskEnvironment task_environment(
      base::test::TaskEnvironment::TimeSource::MOCK_TIME,
      base::test::TaskEnvironment::ThreadPoolExecutionMode::QUEUED);
  const base::TimeTicks start_time = task_environment.NowTicks();

  auto logger = std::make_unique<MemoryMetricsLogger>();
  logger.reset();

  task_environment.FastForwardUntilNoTasksRemain();
  EXPECT_EQ(task_environment.NowTicks(), start_time);
}

}  // namespace metrics
