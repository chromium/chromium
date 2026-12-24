// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/first_run/live_activity/model/first_run_live_activity_service.h"

#import <memory>
#import <utility>

#import "base/test/scoped_feature_list.h"
#import "ios/chrome/browser/first_run/live_activity/model/fake_first_run_live_activity_controller.h"
#import "ios/chrome/browser/first_run/live_activity/public/features.h"
#import "ios/chrome/browser/first_run/live_activity/public/first_run_live_activity_constants.h"
#import "ios/chrome/browser/live_activity/public/features.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

namespace {

// Unit tests for `FirstRunLiveActivityService`.
class FirstRunLiveActivityServiceTest : public PlatformTest {
 public:
  FirstRunLiveActivityServiceTest() {
    scoped_feature_list_.InitWithFeatures(
        {kIOSLiveActivityManager, kFreLiveActivity}, {});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Tests that `RestoreStepFromPreviousSession()` passes through valid steps
// and maps out of enum range raw values to `FirstRunLiveActivityStep::kNone`.
TEST_F(FirstRunLiveActivityServiceTest, SanitizesOutOfRangeRawStepsToNone) {
  FakeFirstRunLiveActivityController* controller =
      [[FakeFirstRunLiveActivityController alloc] init];
  FirstRunLiveActivityService service(controller);

  controller.previousSessionStep =
      std::to_underlying(FirstRunLiveActivityStep::kSignIn);
  EXPECT_EQ(service.RestoreStepFromPreviousSession(),
            FirstRunLiveActivityStep::kSignIn);

  const NSInteger kInvalidRawSteps[] = {
      -1,
      std::to_underlying(FirstRunLiveActivityStep::kMaxValue) + 1,
      99,
  };
  for (NSInteger raw_step : kInvalidRawSteps) {
    SCOPED_TRACE(raw_step);
    controller.previousSessionStep = raw_step;
    EXPECT_EQ(service.RestoreStepFromPreviousSession(),
              FirstRunLiveActivityStep::kNone);
  }

  service.Shutdown();
}

// Tests that `Shutdown()` forwards to the controller, clears its delegate,
// and releases the controller.
TEST_F(FirstRunLiveActivityServiceTest,
       ShutdownForwardsToControllerAndClearsDelegate) {
  __weak FakeFirstRunLiveActivityController* weak_controller = nil;
  std::unique_ptr<FirstRunLiveActivityService> service;

  @autoreleasepool {
    FakeFirstRunLiveActivityController* controller =
        [[FakeFirstRunLiveActivityController alloc] init];
    weak_controller = controller;
    service = std::make_unique<FirstRunLiveActivityService>(controller);

    EXPECT_NE(controller.delegate, nil);

    service->Shutdown();

    EXPECT_TRUE(controller.isShutdownCalled);
    EXPECT_EQ(controller.delegate, nil);
  }

  EXPECT_EQ(weak_controller, nil);
}

}  // namespace
