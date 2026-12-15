// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/enterprise/data_controls/model/pasteboard_observer.h"

#import <UIKit/UIKit.h>

#import <utility>
#import <vector>

#import "base/functional/bind.h"
#import "base/functional/callback.h"
#import "base/functional/callback_helpers.h"
#import "base/memory/weak_ptr.h"
#import "base/test/bind.h"
#import "base/test/task_environment.h"
#import "base/test/test_future.h"
#import "components/open_from_clipboard/clipboard_async_wrapper_ios.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"

namespace {

void PostNotification(NSNotificationName name) {
  [[NSNotificationCenter defaultCenter] postNotificationName:name object:nil];
}

}  // namespace

class PasteboardObserverTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    mock_pasteboard_ = OCMPartialMock(UIPasteboard.generalPasteboard);
    OCMStub([mock_pasteboard_ changeCount])
        .andDo(base::CallbackToBlock(
            base::BindRepeating(&PasteboardObserverTest::HandleChangeCount,
                                weak_ptr_factory_.GetWeakPtr())));
    observer_ = [[PasteboardObserver alloc]
        initWithCallback:base::BindRepeating(
                             &PasteboardObserverTest::OnPasteboardChanged,
                             base::Unretained(this))];
  }

  void TearDown() override {
    [observer_ stopObserving];
    observer_ = nil;
    EXPECT_TRUE(FlushPasteboardQueue());
    [mock_pasteboard_ stopMocking];
    mock_pasteboard_ = nil;
    PlatformTest::TearDown();
  }

  void HandleChangeCount(NSInvocation* invocation) {
    NSInteger value = change_count_;
    [invocation setReturnValue:&value];
  }

  void OnPasteboardChanged(UIPasteboard* pasteboard) {
    notified_change_counts_.push_back(pasteboard.changeCount);
    if (on_change_) {
      std::move(on_change_).Run();
    }
  }

  // Drains all previously enqueued `GetGeneralPasteboard()` calls and their
  // main-sequence replies by waiting for a trailing call on the shared queue.
  [[nodiscard]] bool FlushPasteboardQueue() {
    base::test::TestFuture<UIPasteboard*> future;
    GetGeneralPasteboard(future.GetCallback());
    return future.Wait();
  }

  [[nodiscard]] bool PostAndFlush(NSNotificationName name) {
    PostNotification(name);
    return FlushPasteboardQueue();
  }

  base::test::TaskEnvironment task_environment_;
  NSInteger change_count_ = 5;
  id mock_pasteboard_;
  // Declared before `observer_` because `observer_`'s callback accesses these
  // members via `base::Unretained(this)`.
  std::vector<NSInteger> notified_change_counts_;
  base::OnceClosure on_change_;
  PasteboardObserver* observer_;
  base::WeakPtrFactory<PasteboardObserverTest> weak_ptr_factory_{this};
};

// Tests that `PasteboardObserver` invokes its callback once (and does not
// re-invoke it on the trailing unchanged `willResignActive:` reply) when
// `UIPasteboardChangedNotification` is immediately followed by
// `UIApplicationWillResignActiveNotification`.
TEST_F(PasteboardObserverTest,
       NotifiesWhenPasteboardChangedFollowedByWillResignActive) {
  PostNotification(UIPasteboardChangedNotification);
  PostNotification(UIApplicationWillResignActiveNotification);
  ASSERT_TRUE(FlushPasteboardQueue());

  EXPECT_EQ(notified_change_counts_, (std::vector<NSInteger>{5}));
}

// Tests that an in-flight `UIApplicationWillResignActiveNotification` reply
// does not suppress a follow-up change written from inside the callback (such
// as replacing pasteboard content with a placeholder).
TEST_F(PasteboardObserverTest,
       NotifiesWhenCallbackModifiesPasteboardWhileWillResignActivePending) {
  on_change_ = base::BindLambdaForTesting([&] {
    change_count_ = 6;
    PostNotification(UIPasteboardChangedNotification);
  });

  PostNotification(UIPasteboardChangedNotification);
  PostNotification(UIApplicationWillResignActiveNotification);
  // First flush processes the initial notifications and runs `on_change_`;
  // second flush drains the follow-up `UIPasteboardChangedNotification`.
  ASSERT_TRUE(FlushPasteboardQueue());
  ASSERT_TRUE(FlushPasteboardQueue());

  EXPECT_EQ(notified_change_counts_, (std::vector<NSInteger>{5, 6}));
}

// Tests that a baseline read from `UIApplicationWillResignActiveNotification`
// does not suppress a `UIPasteboardChangedNotification` observing the same
// change count.
TEST_F(PasteboardObserverTest,
       NotifiesWhenWillResignActivePrecedesPasteboardChanged) {
  PostNotification(UIApplicationWillResignActiveNotification);
  PostNotification(UIPasteboardChangedNotification);
  ASSERT_TRUE(FlushPasteboardQueue());

  EXPECT_EQ(notified_change_counts_, (std::vector<NSInteger>{5}));
}

// Tests that an initial `UIApplicationDidBecomeActiveNotification` with no
// prior baseline records the baseline silently without suppressing a subsequent
// `UIPasteboardChangedNotification` for the same change count.
TEST_F(PasteboardObserverTest,
       DidBecomeActiveEstablishesBaselineWithoutNotifying) {
  ASSERT_TRUE(PostAndFlush(UIApplicationDidBecomeActiveNotification));
  EXPECT_TRUE(notified_change_counts_.empty());

  ASSERT_TRUE(PostAndFlush(UIPasteboardChangedNotification));
  EXPECT_EQ(notified_change_counts_, (std::vector<NSInteger>{5}));
}

// Tests that `UIApplicationWillResignActiveNotification` establishes a silent
// initial baseline, notifies (and deduplicates) when `changeCount` advances
// after a baseline exists, and lets `didBecomeActive:` detect external changes.
TEST_F(PasteboardObserverTest,
       WillResignActiveTracksBaselineAndNotifiesOnChange) {
  ASSERT_TRUE(PostAndFlush(UIApplicationWillResignActiveNotification));
  EXPECT_TRUE(notified_change_counts_.empty());

  ASSERT_TRUE(PostAndFlush(UIApplicationDidBecomeActiveNotification));
  EXPECT_TRUE(notified_change_counts_.empty());

  change_count_ = 6;
  PostNotification(UIApplicationWillResignActiveNotification);
  PostNotification(UIPasteboardChangedNotification);
  ASSERT_TRUE(FlushPasteboardQueue());
  EXPECT_EQ(notified_change_counts_, (std::vector<NSInteger>{6}));

  change_count_ = 7;
  ASSERT_TRUE(PostAndFlush(UIApplicationDidBecomeActiveNotification));
  EXPECT_EQ(notified_change_counts_, (std::vector<NSInteger>{6, 7}));
}
