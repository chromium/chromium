// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/first_run/live_activity/model/first_run_live_activity_service.h"

#import <memory>
#import <optional>
#import <utility>

#import "base/metrics/field_trial_params.h"
#import "base/test/scoped_feature_list.h"
#import "base/time/time.h"
#import "ios/chrome/browser/first_run/live_activity/model/fake_first_run_live_activity_controller.h"
#import "ios/chrome/browser/first_run/live_activity/public/features.h"
#import "ios/chrome/browser/first_run/live_activity/public/first_run_live_activity_constants.h"
#import "ios/chrome/browser/live_activity/public/features.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

namespace {

// Asserts that `config` is a non-nil dismissing configuration with the expected
// durations.
void ExpectDismissingConfig(FirstRunLiveActivityConfig* config,
                            base::TimeDelta dynamic_island_duration,
                            base::TimeDelta lock_screen_duration) {
  ASSERT_NE(config, nil);
  EXPECT_EQ(config.timeoutBehavior, FirstRunLiveActivityTimeoutBehaviorDismiss);
  EXPECT_DOUBLE_EQ(config.dynamicIslandDuration,
                   dynamic_island_duration.InSecondsF());
  EXPECT_DOUBLE_EQ(config.lockScreenDuration,
                   lock_screen_duration.InSecondsF());
}

// Asserts that `config` is a non-nil dimming configuration with the expected
// duration.
void ExpectDimmingConfig(FirstRunLiveActivityConfig* config,
                         base::TimeDelta dimming_duration) {
  ASSERT_NE(config, nil);
  EXPECT_EQ(config.timeoutBehavior, FirstRunLiveActivityTimeoutBehaviorDim);
  EXPECT_DOUBLE_EQ(config.dynamicIslandDuration, dimming_duration.InSecondsF());
  EXPECT_DOUBLE_EQ(config.lockScreenDuration, dimming_duration.InSecondsF());
}

// Unit tests for `FirstRunLiveActivityService`.
class FirstRunLiveActivityServiceTest : public PlatformTest {
 public:
  FirstRunLiveActivityServiceTest() {
    scoped_feature_list_.InitWithFeatures(
        {kIOSLiveActivityManager, kFreLiveActivity}, {});
  }

  void SetUp() override {
    PlatformTest::SetUp();
    controller_ = [[FakeFirstRunLiveActivityController alloc] init];
    service_.emplace(controller_);
  }

  void TearDown() override {
    if (service_.has_value()) {
      service_->Shutdown();
      service_.reset();
    }
    controller_ = nil;
    PlatformTest::TearDown();
  }

 protected:
  // Forwards a controller state change to the service via its delegate bridge.
  void NotifyStateChange(LiveActivityStateObjC state) {
    [controller_.delegate firstRunLiveActivityController:controller_
                                          didChangeState:state];
  }

  FakeFirstRunLiveActivityController* controller_;
  std::optional<FirstRunLiveActivityService> service_;

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Tests that `RestoreStepFromPreviousSession()` passes through valid steps
// and maps out of enum range raw values to `FirstRunLiveActivityStep::kNone`.
TEST_F(FirstRunLiveActivityServiceTest, SanitizesOutOfRangeRawStepsToNone) {
  controller_.previousSessionStep =
      std::to_underlying(FirstRunLiveActivityStep::kSignIn);
  EXPECT_EQ(service_->RestoreStepFromPreviousSession(),
            FirstRunLiveActivityStep::kSignIn);

  const NSInteger kInvalidRawSteps[] = {
      -1,
      std::to_underlying(FirstRunLiveActivityStep::kMaxValue) + 1,
      99,
  };
  for (NSInteger raw_step : kInvalidRawSteps) {
    SCOPED_TRACE(raw_step);
    controller_.previousSessionStep = raw_step;
    EXPECT_EQ(service_->RestoreStepFromPreviousSession(),
              FirstRunLiveActivityStep::kNone);
  }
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

// Tests that `StageActivity()` stages without activating, `StartActivity()`
// activates the staged step with the default config, ignores duplicate starts
// while active, updates an active activity after staging a new step, and
// ignores `FirstRunLiveActivityStep::kNone`.
TEST_F(FirstRunLiveActivityServiceTest,
       StageAndStartForwardsDefaultConfigAndIgnoresNone) {
  service_->StageActivity(FirstRunLiveActivityStep::kNone);
  EXPECT_EQ(controller_.stageCount, 0);

  service_->StageActivity(FirstRunLiveActivityStep::kSignIn);
  EXPECT_EQ(controller_.stageCount, 1);
  EXPECT_EQ(controller_.stagedStep,
            std::to_underlying(FirstRunLiveActivityStep::kSignIn));
  EXPECT_EQ(controller_.startedStep,
            std::to_underlying(FirstRunLiveActivityStep::kNone));

  service_->StartActivity();
  EXPECT_EQ(controller_.startCount, 1);
  EXPECT_EQ(controller_.stagedStep,
            std::to_underlying(FirstRunLiveActivityStep::kNone));
  EXPECT_EQ(controller_.startedStep,
            std::to_underlying(FirstRunLiveActivityStep::kSignIn));
  ExpectDismissingConfig(controller_.lastConfig, base::Seconds(20),
                         base::Hours(1));

  // Starting again without staging a new step is a no-op.
  service_->StartActivity();
  EXPECT_EQ(controller_.startCount, 1);

  // Staging a new step while active allows updating on the next start.
  service_->StageActivity(FirstRunLiveActivityStep::kHistorySync);
  service_->StartActivity();
  EXPECT_EQ(controller_.startCount, 2);
  EXPECT_EQ(controller_.startedStep,
            std::to_underlying(FirstRunLiveActivityStep::kHistorySync));
}

// Tests that `StartActivity()` is a no-op when no step is staged, including
// after restoring an active step from a previous session.
TEST_F(FirstRunLiveActivityServiceTest, StartWithoutStagingIsNoOp) {
  service_->StartActivity();
  EXPECT_EQ(controller_.startCount, 0);
  EXPECT_EQ(controller_.startedStep,
            std::to_underlying(FirstRunLiveActivityStep::kNone));

  controller_.previousSessionStep =
      std::to_underlying(FirstRunLiveActivityStep::kSignIn);
  EXPECT_EQ(service_->RestoreStepFromPreviousSession(),
            FirstRunLiveActivityStep::kSignIn);
  service_->StartActivity();
  EXPECT_EQ(controller_.startCount, 0);
}

// Tests that a late start callback arriving while a new step is staged does not
// clear the staged state or skip the next `StartActivity()`.
TEST_F(FirstRunLiveActivityServiceTest,
       LateDidStartCallbackWhileStagedDoesNotSkipNextStart) {
  service_->StageActivity(FirstRunLiveActivityStep::kSignIn);
  [controller_.delegate firstRunLiveActivityControllerDidStart:controller_];

  service_->StartActivity();
  EXPECT_EQ(controller_.startCount, 1);
  EXPECT_EQ(controller_.startedStep,
            std::to_underlying(FirstRunLiveActivityStep::kSignIn));
}

// Tests that `EndActivityForForegroundReturn()` returns `true` only when
// ending an active, non-stale activity, and clears any staged step.
TEST_F(FirstRunLiveActivityServiceTest,
       EndActivityForForegroundReturnReturnsTrueOnlyWhenActiveAndNotStale) {
  EXPECT_FALSE(service_->EndActivityForForegroundReturn());

  service_->StageActivity(FirstRunLiveActivityStep::kSignIn);
  EXPECT_FALSE(service_->EndActivityForForegroundReturn());
  service_->StartActivity();
  EXPECT_EQ(controller_.startCount, 0);

  service_->StageActivity(FirstRunLiveActivityStep::kSignIn);
  service_->StartActivity();
  EXPECT_TRUE(service_->EndActivityForForegroundReturn());
  EXPECT_FALSE(service_->EndActivityForForegroundReturn());

  service_->StageActivity(FirstRunLiveActivityStep::kSignIn);
  service_->StartActivity();
  NotifyStateChange(LiveActivityStateObjCStale);
  EXPECT_FALSE(service_->EndActivityForForegroundReturn());

  service_->StageActivity(FirstRunLiveActivityStep::kSignIn);
  service_->StartActivity();
  controller_.stale = YES;
  EXPECT_FALSE(service_->EndActivityForForegroundReturn());
}

// Tests that a `.dismissed` callback stops future activity starts only when the
// activity was not already stale.
TEST_F(FirstRunLiveActivityServiceTest,
       DismissedStopsFutureStartsOnlyWhenNotStale) {
  service_->StageActivity(FirstRunLiveActivityStep::kSignIn);
  service_->StartActivity();
  NotifyStateChange(LiveActivityStateObjCStale);
  NotifyStateChange(LiveActivityStateObjCDismissed);
  service_->StageActivity(FirstRunLiveActivityStep::kHistorySync);
  service_->StartActivity();
  EXPECT_EQ(controller_.startCount, 2);
  EXPECT_EQ(controller_.startedStep,
            std::to_underlying(FirstRunLiveActivityStep::kHistorySync));

  NotifyStateChange(LiveActivityStateObjCDismissed);
  EXPECT_EQ(controller_.endCount, 0);
  service_->StageActivity(FirstRunLiveActivityStep::kDefaultBrowserPromo);
  service_->StartActivity();
  EXPECT_EQ(controller_.startCount, 2);
}

// Tests that a synchronous `.dismissed` callback reported during
// `EndActivityForForegroundReturn()` returns `false` and stops future starts.
TEST_F(FirstRunLiveActivityServiceTest,
       SuspendedDismissalDuringEndStopsFutureStarts) {
  service_->StageActivity(FirstRunLiveActivityStep::kSignIn);
  service_->StartActivity();
  controller_.dismissedWhileSuspended = YES;

  EXPECT_FALSE(service_->EndActivityForForegroundReturn());

  service_->StageActivity(FirstRunLiveActivityStep::kHistorySync);
  service_->StartActivity();
  EXPECT_EQ(controller_.startCount, 1);
}

// Tests that a `.disabled` callback stops future activity starts even after
// `.stale` without re-entering the controller.
TEST_F(FirstRunLiveActivityServiceTest,
       DisabledStopsFutureStartsEvenAfterStale) {
  service_->StageActivity(FirstRunLiveActivityStep::kSignIn);
  service_->StartActivity();
  NotifyStateChange(LiveActivityStateObjCStale);
  NotifyStateChange(LiveActivityStateObjCDisabled);

  service_->StageActivity(FirstRunLiveActivityStep::kHistorySync);
  service_->StartActivity();
  EXPECT_EQ(controller_.stageCount, 1);
  EXPECT_EQ(controller_.startCount, 1);
  EXPECT_EQ(controller_.endCount, 0);
}

// Initializes `scoped_feature_list` with `kIOSLiveActivityManager` and
// `kFreLiveActivity` enabled with `params`.
void EnableFreLiveActivityWithParams(
    base::test::ScopedFeatureList& scoped_feature_list,
    const base::FieldTrialParams& params) {
  scoped_feature_list.InitWithFeaturesAndParameters(
      {{kIOSLiveActivityManager, {}}, {kFreLiveActivity, params}}, {});
}

using FirstRunLiveActivityServiceCustomParamsTest = PlatformTest;

// Runs a single stage-and-start cycle with `params` and returns the resulting
// `FirstRunLiveActivityConfig` passed to the controller.
FirstRunLiveActivityConfig* StartActivityWithParams(
    const base::FieldTrialParams& params) {
  base::test::ScopedFeatureList scoped_feature_list;
  EnableFreLiveActivityWithParams(scoped_feature_list, params);
  FakeFirstRunLiveActivityController* controller =
      [[FakeFirstRunLiveActivityController alloc] init];
  FirstRunLiveActivityService service(controller);
  service.StageActivity(FirstRunLiveActivityStep::kSignIn);
  service.StartActivity();
  FirstRunLiveActivityConfig* config = controller.lastConfig;
  service.Shutdown();
  return config;
}

// Tests that `FirstRunLiveActivityService::StartActivity()` builds a dismissing
// config with clamped Finch params for negative, zero, and upper-bound
// durations.
TEST_F(FirstRunLiveActivityServiceCustomParamsTest,
       ForwardsDismissingConfigFromFinchParams) {
  ExpectDismissingConfig(
      StartActivityWithParams(
          {{kFreLiveActivityDynamicIslandDurationSecondsParam, "-5"},
           {kFreLiveActivityLockScreenDurationSecondsParam, "1"}}),
      base::Seconds(0), base::Seconds(10));

  ExpectDismissingConfig(
      StartActivityWithParams(
          {{kFreLiveActivityDynamicIslandDurationSecondsParam, "0"},
           {kFreLiveActivityLockScreenDurationSecondsParam, "10"}}),
      base::Seconds(0), base::Seconds(10));

  ExpectDismissingConfig(
      StartActivityWithParams(
          {{kFreLiveActivityDynamicIslandDurationSecondsParam, "60"},
           {kFreLiveActivityLockScreenDurationSecondsParam, "32400"}}),
      base::Seconds(25), base::Hours(4));
}

// Tests that `FirstRunLiveActivityService::StartActivity()` builds a dimming
// config capped at 8 hours when `timeout_behavior` is `"dim"`, ignoring
// `dynamic_island_duration_seconds`.
TEST_F(FirstRunLiveActivityServiceCustomParamsTest,
       ForwardsDimmingConfigWhenTimeoutBehaviorIsDim) {
  ExpectDimmingConfig(
      StartActivityWithParams(
          {{kFreLiveActivityTimeoutBehaviorParam,
            kFreLiveActivityTimeoutBehaviorDim},
           {kFreLiveActivityDynamicIslandDurationSecondsParam, "10"},
           {kFreLiveActivityLockScreenDurationSecondsParam, "32400"}}),
      base::Hours(8));
}

}  // namespace
