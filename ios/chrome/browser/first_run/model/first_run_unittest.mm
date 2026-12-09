// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/first_run/model/first_run.h"

#import <atomic>
#import <optional>

#import "base/files/file.h"
#import "base/functional/bind.h"
#import "base/run_loop.h"
#import "base/task/thread_pool.h"
#import "base/test/task_environment.h"
#import "components/startup_metric_utils/browser/startup_metric_utils.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

namespace {

using startup_metric_utils::FirstRunSentinelCreationResult;

using FirstRunTest = PlatformTest;

// Tests that a missing sentinel reports first run and has no sentinel info.
TEST_F(FirstRunTest, IsChromeFirstRunWithoutSentinel) {
  EXPECT_FALSE(FirstRun::GetSentinelInfo().has_value());
  EXPECT_TRUE(FirstRun::IsChromeFirstRun());
  EXPECT_FALSE(FirstRun::GetSentinelInfo().has_value());
}

// Tests that CreateSentinel() creates the sentinel file, populates
// GetSentinelInfo(), and reports kFilePathExists on a second call.
TEST_F(FirstRunTest, CreateSentinelPopulatesSentinelInfo) {
  base::File::Error error = base::File::FILE_OK;
  EXPECT_EQ(FirstRun::CreateSentinel(&error),
            FirstRunSentinelCreationResult::kSuccess);

  std::optional<base::File::Info> info = FirstRun::GetSentinelInfo();
  ASSERT_TRUE(info.has_value());
  EXPECT_FALSE(info->creation_time.is_null());

  EXPECT_EQ(FirstRun::CreateSentinel(&error),
            FirstRunSentinelCreationResult::kFilePathExists);

  FirstRun::ClearStateForTesting();
  EXPECT_FALSE(FirstRun::GetSentinelInfo().has_value());
  EXPECT_FALSE(FirstRun::IsChromeFirstRun());
  EXPECT_TRUE(FirstRun::GetSentinelInfo().has_value());
}

// Tests that LoadSentinelInfo() loads existing sentinel info after clearing
// cached state, and leaves it empty when no sentinel exists.
TEST_F(FirstRunTest, LoadSentinelInfo) {
  FirstRun::LoadSentinelInfo();
  EXPECT_FALSE(FirstRun::GetSentinelInfo().has_value());

  ASSERT_EQ(FirstRun::CreateSentinel(/*error=*/nullptr),
            FirstRunSentinelCreationResult::kSuccess);
  FirstRun::ClearStateForTesting();
  EXPECT_FALSE(FirstRun::GetSentinelInfo().has_value());

  FirstRun::LoadSentinelInfo();
  std::optional<base::File::Info> info = FirstRun::GetSentinelInfo();
  ASSERT_TRUE(info.has_value());
  EXPECT_FALSE(info->creation_time.is_null());
}

// Tests that RemoveSentinel() deletes the sentinel file.
TEST_F(FirstRunTest, RemoveSentinel) {
  ASSERT_EQ(FirstRun::CreateSentinel(/*error=*/nullptr),
            FirstRunSentinelCreationResult::kSuccess);
  EXPECT_TRUE(FirstRun::RemoveSentinel());

  FirstRun::ClearStateForTesting();
  EXPECT_TRUE(FirstRun::IsChromeFirstRun());
  EXPECT_FALSE(FirstRun::GetSentinelInfo().has_value());
}

// Tests that concurrent CreateSentinel() on a ThreadPool worker and
// GetSentinelInfo() on the main thread observe either no value or valid
// sentinel info, and populate the final info.
TEST_F(FirstRunTest, ConcurrentCreateSentinelAndGetSentinelInfo) {
  base::test::TaskEnvironment task_environment;

  for (int i = 0; i < 20; ++i) {
    FirstRun::RemoveSentinel();
    FirstRun::ClearStateForTesting();

    std::atomic<bool> done{false};
    FirstRunSentinelCreationResult result =
        FirstRunSentinelCreationResult::kFileSystemError;
    base::RunLoop run_loop;

    base::ThreadPool::PostTaskAndReply(
        FROM_HERE, {base::MayBlock()},
        base::BindOnce(
            [](std::atomic<bool>* done,
               FirstRunSentinelCreationResult* result) {
              *result = FirstRun::CreateSentinel(/*error=*/nullptr);
              done->store(true, std::memory_order_release);
            },
            &done, &result),
        run_loop.QuitClosure());

    while (!done.load(std::memory_order_acquire)) {
      std::optional<base::File::Info> info = FirstRun::GetSentinelInfo();
      if (info.has_value()) {
        EXPECT_FALSE(info->creation_time.is_null());
      }
    }

    run_loop.Run();

    EXPECT_EQ(result, FirstRunSentinelCreationResult::kSuccess);
    std::optional<base::File::Info> final_info = FirstRun::GetSentinelInfo();
    ASSERT_TRUE(final_info.has_value());
    EXPECT_FALSE(final_info->creation_time.is_null());
  }
}

}  // namespace
