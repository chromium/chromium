// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/input_monitor/local_mouse_input_monitor_mac.h"

#include <memory>

#include "base/functional/callback_helpers.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/task_environment.h"
#include "base/test/test_simple_task_runner.h"
#include "remoting/host/input_monitor/local_input_monitor.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace remoting {
namespace {

TEST(LocalMouseInputMonitorMacTest, CreateFailurePostsErrorToCallerSequence) {
  base::test::SingleThreadTaskEnvironment task_environment;
  auto ui_task_runner = base::MakeRefCounted<base::TestSimpleTaskRunner>();
  auto force_failure = ForceMouseEventTapCreationFailureForTesting();

  int error_count = 0;
  base::RunLoop run_loop;

  std::unique_ptr<LocalInputMonitor> monitor = LocalInputMonitor::Create(
      task_environment.GetMainThreadTaskRunner(), ui_task_runner);
  monitor->StartMonitoring(base::DoNothing(),
                           LocalInputMonitor::KeyPressedCallback(),
                           base::BindLambdaForTesting([&] {
                             ++error_count;
                             run_loop.Quit();
                           }));

  ui_task_runner->RunPendingTasks();
  EXPECT_EQ(error_count, 0);

  run_loop.Run();
  EXPECT_EQ(error_count, 1);

  monitor.reset();
  ui_task_runner->RunPendingTasks();
}

}  // namespace
}  // namespace remoting
