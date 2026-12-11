// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/fullscreen/model/fullscreen_progress_animator.h"

#import <QuartzCore/QuartzCore.h>

#import "base/functional/bind.h"
#import "base/functional/callback_helpers.h"
#import "base/memory/ref_counted.h"
#import "base/memory/scoped_refptr.h"
#import "base/memory/weak_ptr.h"
#import "base/time/time.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"

// Testing category exposing `-handleDisplayLink:` so unit tests can drive
// synthetic display-link ticks deterministically.
@interface FullscreenProgressAnimator (Testing)
- (void)handleDisplayLink:(CADisplayLink*)displayLink;
@end

namespace {

// Multi-second duration so scheduling stalls on loaded CI bots cannot exhaust
// the animation before synthetic ticks run.
constexpr base::TimeDelta kDuration = base::Seconds(10);

// Returns a mock `CADisplayLink` whose `targetTimestamp` reads
// `timestamp->data`.
CADisplayLink* CreateMockDisplayLink(
    scoped_refptr<base::RefCountedData<CFTimeInterval>> timestamp) {
  id mock_display_link = OCMClassMock([CADisplayLink class]);
  [[[mock_display_link stub] andDo:^(NSInvocation* invocation) {
    CFTimeInterval value = timestamp->data;
    [invocation setReturnValue:&value];
  }] targetTimestamp];
  return mock_display_link;
}

// Test fixture for `FullscreenProgressAnimator`.
class FullscreenProgressAnimatorTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    auto update_handler = base::CallbackToBlock(
        base::BindRepeating(&FullscreenProgressAnimatorTest::OnProgressUpdate,
                            weak_ptr_factory_.GetWeakPtr()));
    animator_ = [[FullscreenProgressAnimator alloc]
        initWithUpdateHandler:update_handler];
  }

  void TearDown() override {
    [animator_ stop];
    animator_ = nil;
    PlatformTest::TearDown();
  }

  // Records each progress update emitted by `animator_`.
  void OnProgressUpdate(double eased_progress) {
    last_progress_ = eased_progress;
    update_count_++;
  }

  FullscreenProgressAnimator* animator_ = nil;
  double last_progress_ = -1.0;
  int update_count_ = 0;
  base::WeakPtrFactory<FullscreenProgressAnimatorTest> weak_ptr_factory_{this};
};

// Tests display-link interpolation, superseding mid-flight, and completion.
TEST_F(FullscreenProgressAnimatorTest, AnimateWithDurationRunsToCompletion) {
  [animator_ animateWithDuration:kDuration initialVelocity:0.0];
  EXPECT_TRUE(animator_.animating);

  CFTimeInterval start_time = CACurrentMediaTime();
  auto timestamp = base::MakeRefCounted<base::RefCountedData<CFTimeInterval>>(
      start_time + 0.16);
  CADisplayLink* display_link = CreateMockDisplayLink(timestamp);

  // First tick advances immediately relative to `CACurrentMediaTime()`.
  [animator_ handleDisplayLink:display_link];
  EXPECT_GT(last_progress_, 0.0);
  EXPECT_LT(last_progress_, 1.0);
  const double first_tick_progress = last_progress_;

  timestamp->data = start_time + 5.0;
  [animator_ handleDisplayLink:display_link];
  EXPECT_GT(last_progress_, first_tick_progress);
  EXPECT_LT(last_progress_, 1.0);

  // Superseding resets the timeline without completing early. A timestamp at
  // or before the new start time clamps elapsed time to 0.
  const CFTimeInterval before_supersede = CACurrentMediaTime();
  [animator_ animateWithDuration:kDuration initialVelocity:0.0];
  start_time = CACurrentMediaTime();
  timestamp->data = before_supersede;
  [animator_ handleDisplayLink:display_link];
  EXPECT_TRUE(animator_.animating);
  EXPECT_DOUBLE_EQ(0.0, last_progress_);

  // Advance past `kDuration` with a margin so floating-point rounding when
  // `start_time` matches `_animationStartTime` cannot leave `elapsed` just
  // below `kDuration`.
  timestamp->data = start_time + kDuration.InSecondsF() + 1.0;
  [animator_ handleDisplayLink:display_link];
  EXPECT_FALSE(animator_.animating);
  EXPECT_DOUBLE_EQ(1.0, last_progress_);
  EXPECT_EQ(4, update_count_);
}

// Tests that `stop` cancels without invoking the handler and non-positive
// durations finish synchronously at 1.0.
TEST_F(FullscreenProgressAnimatorTest, StopAndNonPositiveDuration) {
  [animator_ animateWithDuration:base::Milliseconds(300) initialVelocity:0.0];
  [animator_ stop];
  EXPECT_FALSE(animator_.animating);
  EXPECT_EQ(0, update_count_);

  [animator_ animateWithDuration:base::TimeDelta() initialVelocity:0.0];
  EXPECT_FALSE(animator_.animating);
  EXPECT_DOUBLE_EQ(1.0, last_progress_);
  EXPECT_EQ(1, update_count_);
}

// Tests that high initial velocity overshoots 1.0 before settling at 1.0.
TEST_F(FullscreenProgressAnimatorTest,
       HighInitialVelocityOvershootsAndSettles) {
  [animator_ animateWithDuration:kDuration initialVelocity:4.0];
  const CFTimeInterval start_time = CACurrentMediaTime();
  auto timestamp = base::MakeRefCounted<base::RefCountedData<CFTimeInterval>>(
      start_time + 2.5);
  CADisplayLink* display_link = CreateMockDisplayLink(timestamp);

  [animator_ handleDisplayLink:display_link];
  EXPECT_GT(last_progress_, 1.0);

  timestamp->data = start_time + kDuration.InSecondsF() + 1.0;
  [animator_ handleDisplayLink:display_link];
  EXPECT_FALSE(animator_.animating);
  EXPECT_DOUBLE_EQ(1.0, last_progress_);
}

}  // namespace
