// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/quic/quic_task_runner.h"

#include "base/task/single_thread_task_runner.h"
#include "net/base/features.h"
#include "net/base/scheduler/task_runner.h"
#include "net/test/test_with_task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace net {
namespace {

class QuicTaskRunnerTest : public TestWithTaskEnvironment,
                           public ::testing::WithParamInterface<bool> {
 public:
  QuicTaskRunnerTest() {
    AddScopedFeatureList().InitWithFeatureState(features::kNetTaskSchedulerQuic,
                                                GetParam());
  }
};

TEST_P(QuicTaskRunnerTest, GetTaskRunnerRespectsFeatureFlag) {
  if (GetParam()) {
    EXPECT_EQ(GetQuicTaskRunner(RequestPriority::HIGHEST),
              GetTaskRunner(RequestPriority::HIGHEST));
    EXPECT_EQ(GetQuicTaskRunner(RequestPriority::DEFAULT_PRIORITY),
              GetTaskRunner(RequestPriority::DEFAULT_PRIORITY));
    EXPECT_NE(GetQuicTaskRunner(RequestPriority::HIGHEST),
              GetQuicTaskRunner(RequestPriority::DEFAULT_PRIORITY));
  } else {
    EXPECT_EQ(GetQuicTaskRunner(RequestPriority::HIGHEST),
              base::SingleThreadTaskRunner::GetCurrentDefault());
    EXPECT_EQ(GetQuicTaskRunner(RequestPriority::DEFAULT_PRIORITY),
              base::SingleThreadTaskRunner::GetCurrentDefault());
  }
}

INSTANTIATE_TEST_SUITE_P(All, QuicTaskRunnerTest, ::testing::Bool());

}  // namespace
}  // namespace net
