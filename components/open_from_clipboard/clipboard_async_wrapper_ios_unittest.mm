// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "components/open_from_clipboard/clipboard_async_wrapper_ios.h"

#import <UIKit/UIKit.h>

#import <vector>

#import "base/apple/scoped_objc_class_swizzler.h"
#import "base/barrier_closure.h"
#import "base/functional/callback.h"
#import "base/memory/scoped_refptr.h"
#import "base/run_loop.h"
#import "base/synchronization/lock.h"
#import "base/task/sequenced_task_runner.h"
#import "base/test/bind.h"
#import "base/test/task_environment.h"
#import "base/thread_annotations.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

namespace {

// Shared state accessed from both the background thread pool sequence (via
// `+[FakeGeneralPasteboardRecorder generalPasteboard]`) and the main test
// thread. `background_runners` is synchronized via `lock`; `pasteboard` is
// initialized on the main thread before swizzling and read-only until the
// swizzler is destroyed.
struct FakeGeneralPasteboardState {
  base::Lock lock;
  std::vector<scoped_refptr<base::SequencedTaskRunner>> background_runners
      GUARDED_BY(lock);
  UIPasteboard* pasteboard = nil;
};

FakeGeneralPasteboardState* g_fake_pasteboard_state = nullptr;

}  // namespace

@interface FakeGeneralPasteboardRecorder : NSObject
+ (UIPasteboard*)generalPasteboard;
@end

@implementation FakeGeneralPasteboardRecorder

+ (UIPasteboard*)generalPasteboard {
  if (g_fake_pasteboard_state) {
    base::AutoLock auto_lock(g_fake_pasteboard_state->lock);
    g_fake_pasteboard_state->background_runners.push_back(
        base::SequencedTaskRunner::GetCurrentDefault());
    return g_fake_pasteboard_state->pasteboard;
  }
  return nil;
}

@end

namespace {

using ClipboardAsyncWrapperIOSTest = PlatformTest;

// Tests that consecutive `GetGeneralPasteboard()` calls share a single
// background `SequencedTaskRunner` and invoke their callbacks in FIFO order on
// the calling sequence.
TEST_F(ClipboardAsyncWrapperIOSTest,
       ConsecutiveCallsShareSequencedTaskRunnerAndRunInFIFOOrder) {
  base::test::TaskEnvironment task_environment;
  UIPasteboard* expected_pasteboard = UIPasteboard.generalPasteboard;
  scoped_refptr<base::SequencedTaskRunner> calling_runner =
      base::SequencedTaskRunner::GetCurrentDefault();

  FakeGeneralPasteboardState state;
  state.pasteboard = expected_pasteboard;
  g_fake_pasteboard_state = &state;

  {
    base::apple::ScopedObjCClassSwizzler swizzler(
        [UIPasteboard class], [FakeGeneralPasteboardRecorder class],
        @selector(generalPasteboard));

    constexpr int kCallCount = 4;
    std::vector<int> callback_order;
    base::RunLoop run_loop;
    base::RepeatingClosure done =
        base::BarrierClosure(kCallCount, run_loop.QuitClosure());
    for (int i = 0; i < kCallCount; ++i) {
      GetGeneralPasteboard(
          base::BindLambdaForTesting([&, i](UIPasteboard* pasteboard) {
            EXPECT_EQ(pasteboard, expected_pasteboard);
            EXPECT_EQ(base::SequencedTaskRunner::GetCurrentDefault(),
                      calling_runner);
            callback_order.push_back(i);
            done.Run();
          }));
    }

    run_loop.Run();
    EXPECT_EQ(callback_order, (std::vector<int>{0, 1, 2, 3}));
  }

  g_fake_pasteboard_state = nullptr;

  base::AutoLock auto_lock(state.lock);
  ASSERT_EQ(state.background_runners.size(), 4u);
  EXPECT_NE(state.background_runners[0], calling_runner);
  for (const auto& runner : state.background_runners) {
    EXPECT_EQ(runner, state.background_runners[0]);
  }
}

}  // namespace
