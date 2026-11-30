// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/testing/task_environment.h"

#include <limits>
#include <optional>

#include "base/task/thread_pool.h"
#include "base/test/bind.h"
#include "base/test/task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/platform/network/network_state_notifier.h"
#include "third_party/blink/renderer/platform/scheduler/public/main_thread.h"

namespace blink {

enum class SchedulerType {
  kSimple,
  kMainThread,
};

class TaskEnvironmentTest : public testing::Test {
 protected:
  test::TaskEnvironment task_environment_;
};

TEST_F(TaskEnvironmentTest, MainThreadTaskRunner) {
  auto quit_closure = task_environment_.QuitClosure();
  base::ThreadPool::PostTask(
      FROM_HERE, base::BindLambdaForTesting([&]() {
        Thread::MainThread()
            ->GetTaskRunner(MainThreadTaskRunnerRestrictedForTesting())
            ->PostTask(FROM_HERE, base::BindLambdaForTesting([&]() {
                         EXPECT_TRUE(Thread::MainThread()->IsCurrentThread());
                         std::move(quit_closure).Run();
                       }));
      }));

  task_environment_.RunUntilQuit();
}

TEST_F(TaskEnvironmentTest, Isolate) {
  EXPECT_TRUE(task_environment_.isolate());
}

TEST(TaskEnvironmentNetworkStateTest, RestoresNetworkStateOnTeardown) {
  ScopedNetworkStateNotifierStateForTesting outer_guard(
      GetNetworkStateNotifier());
  GetNetworkStateNotifier().SetWebConnection(
      kWebConnectionTypeUnknown, std::numeric_limits<double>::infinity());

  {
    test::TaskEnvironment task_environment;
    GetNetworkStateNotifier().SetSaveDataEnabled(true);
    GetNetworkStateNotifier().SetWebConnection(kWebConnectionTypeCellular3G,
                                               1.5);
    EXPECT_TRUE(GetNetworkStateNotifier().SaveDataEnabled());
    EXPECT_EQ(kWebConnectionTypeCellular3G,
              GetNetworkStateNotifier().ConnectionType());

    GetNetworkStateNotifier().SetSaveDataEnabledOverride(true);
    GetNetworkStateNotifier().SetNetworkConnectionInfoOverride(
        false, kWebConnectionTypeCellular2G,
        WebEffectiveConnectionType::kType2G, 1800, 0.5);
    EXPECT_TRUE(GetNetworkStateNotifier().SaveDataEnabled());
    EXPECT_EQ(kWebConnectionTypeCellular2G,
              GetNetworkStateNotifier().ConnectionType());
    EXPECT_EQ(WebEffectiveConnectionType::kType2G,
              GetNetworkStateNotifier().EffectiveType());
  }

  // Process-level initialization is preserved while per-test mutations and
  // overrides are reverted.
  EXPECT_FALSE(GetNetworkStateNotifier().SaveDataEnabled());
  EXPECT_EQ(kWebConnectionTypeUnknown,
            GetNetworkStateNotifier().ConnectionType());
  EXPECT_EQ(std::numeric_limits<double>::infinity(),
            GetNetworkStateNotifier().MaxBandwidth());
  EXPECT_EQ(WebEffectiveConnectionType::kTypeUnknown,
            GetNetworkStateNotifier().EffectiveType());
}

}  // namespace blink
