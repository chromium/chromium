// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/first_run/live_activity/coordinator/first_run_live_activity_helper.h"

#import <optional>
#import <utility>
#import <vector>

#import "base/test/scoped_feature_list.h"
#import "base/test/task_environment.h"
#import "components/prefs/pref_registry_simple.h"
#import "components/prefs/testing_pref_service.h"
#import "components/signin/public/identity_manager/identity_test_environment.h"
#import "components/web_resource/web_resource_pref_names.h"
#import "ios/chrome/browser/first_run/live_activity/model/fake_first_run_live_activity_controller.h"
#import "ios/chrome/browser/first_run/live_activity/model/first_run_live_activity_service.h"
#import "ios/chrome/browser/first_run/live_activity/public/features.h"
#import "ios/chrome/browser/first_run/live_activity/public/first_run_live_activity_constants.h"
#import "ios/chrome/browser/live_activity/public/features.h"
#import "ios/chrome/browser/screen/ui_bundled/screen_provider+protected.h"
#import "ios/chrome/browser/screen/ui_bundled/screen_provider.h"
#import "ios/chrome/browser/screen/ui_bundled/screen_type.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "ui/base/device_form_factor.h"

namespace {

// Returns a baseline eligible screen sequence matching the current device form
// factor, terminated by `ScreenType::kStepsCompleted`.
std::vector<ScreenType> EligibleScreens() {
  if (ui::GetDeviceFormFactor() == ui::DEVICE_FORM_FACTOR_TABLET) {
    return {ScreenType::kSignIn, ScreenType::kHistorySync,
            ScreenType::kDefaultBrowserPromo, ScreenType::kStepsCompleted};
  }
  return {ScreenType::kSignIn, ScreenType::kHistorySync,
          ScreenType::kDefaultBrowserPromo, ScreenType::kLensInteractivePromo,
          ScreenType::kStepsCompleted};
}

// Unit tests for `FirstRunLiveActivityHelper`.
class FirstRunLiveActivityHelperTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    local_state_.registry()->RegisterBooleanPref(prefs::kEulaAccepted, false);
    controller_ = [[FakeFirstRunLiveActivityController alloc] init];
    first_run_live_activity_service_.emplace(controller_);
  }

  void TearDown() override {
    first_run_live_activity_service_->Shutdown();
    first_run_live_activity_service_.reset();
    controller_ = nil;
    PlatformTest::TearDown();
  }

  // Creates a `FirstRunLiveActivityHelper` backed by `screen_provider` and the
  // fixture's `first_run_live_activity_service_`, `identity_test_env_`, and
  // `local_state_`.
  FirstRunLiveActivityHelper* CreateHelper(ScreenProvider* screen_provider) {
    return [[FirstRunLiveActivityHelper alloc]
        initWithLiveActivityService:&*first_run_live_activity_service_
                     screenProvider:screen_provider
                    identityManager:identity_test_env_.identity_manager()
                         localState:&local_state_];
  }

  // Starts a fresh `FirstRunLiveActivityHelper` with `step` as the restored
  // previous-session step on a fresh `EligibleScreens()` provider, returns the
  // resulting `-nextScreenType`, and disconnects the helper.
  ScreenType StartResumption(FirstRunLiveActivityStep step) {
    controller_.previousSessionStep = std::to_underlying(step);
    ScreenProvider* provider =
        [[ScreenProvider alloc] initWithScreens:EligibleScreens()];
    FirstRunLiveActivityHelper* helper = CreateHelper(provider);
    [helper start];
    ScreenType next_screen = [provider nextScreenType];
    [helper disconnect];
    return next_screen;
  }

  // Must be declared before `task_environment_` so feature overrides are
  // initialized before worker threads start and outlive task environment
  // teardown.
  base::test::ScopedFeatureList scoped_feature_list_{
      {kIOSLiveActivityManager, kFreLiveActivity},
      {}};
  base::test::TaskEnvironment task_environment_;
  TestingPrefServiceSimple local_state_;
  signin::IdentityTestEnvironment identity_test_env_;
  FakeFirstRunLiveActivityController* controller_;
  std::optional<FirstRunLiveActivityService> first_run_live_activity_service_;
};

// Tests that `-start` skips ahead to each restored post-sign-in step when
// `prefs::kEulaAccepted` and step-specific prerequisites are satisfied.
TEST_F(FirstRunLiveActivityHelperTest,
       StartAdvancesToRestoredStepWhenPrerequisitesMet) {
  local_state_.SetBoolean(prefs::kEulaAccepted, true);
  EXPECT_EQ(StartResumption(FirstRunLiveActivityStep::kDefaultBrowserPromo),
            ScreenType::kDefaultBrowserPromo);

  const ScreenType expected_lens_screen =
      ui::GetDeviceFormFactor() == ui::DEVICE_FORM_FACTOR_TABLET
          ? ScreenType::kSignIn
          : ScreenType::kLensInteractivePromo;
  EXPECT_EQ(StartResumption(FirstRunLiveActivityStep::kLensInteractivePromo),
            expected_lens_screen);

  identity_test_env_.MakePrimaryAccountAvailable("user@example.com",
                                                 signin::ConsentLevel::kSignin);
  EXPECT_EQ(StartResumption(FirstRunLiveActivityStep::kHistorySync),
            ScreenType::kHistorySync);
}

// Tests that `-start` leaves the screen cursor at `ScreenType::kSignIn` when
// there is no restored step, when `kHistorySync` lacks a signed-in account,
// or when `prefs::kEulaAccepted` is false for any post-sign-in step.
TEST_F(FirstRunLiveActivityHelperTest,
       StartRefusesResumptionWithoutPrerequisites) {
  EXPECT_EQ(StartResumption(FirstRunLiveActivityStep::kNone),
            ScreenType::kSignIn);

  local_state_.SetBoolean(prefs::kEulaAccepted, true);
  EXPECT_EQ(StartResumption(FirstRunLiveActivityStep::kHistorySync),
            ScreenType::kSignIn);

  local_state_.SetBoolean(prefs::kEulaAccepted, false);
  identity_test_env_.MakePrimaryAccountAvailable("user@example.com",
                                                 signin::ConsentLevel::kSignin);
  constexpr FirstRunLiveActivityStep kPostSignInSteps[] = {
      FirstRunLiveActivityStep::kHistorySync,
      FirstRunLiveActivityStep::kDefaultBrowserPromo,
      FirstRunLiveActivityStep::kLensInteractivePromo,
  };
  for (FirstRunLiveActivityStep step : kPostSignInSteps) {
    SCOPED_TRACE(std::to_underlying(step));
    EXPECT_EQ(StartResumption(step), ScreenType::kSignIn);
  }
}

// Tests that `-start`, `-didPresentScreen:inForeground:`, and
// `-didEnterBackground` do not resume, stage, or start on an ineligible screen
// sequence even when prerequisites pass.
TEST_F(FirstRunLiveActivityHelperTest, IgnoresIneligibleScreenSequence) {
  local_state_.SetBoolean(prefs::kEulaAccepted, true);
  controller_.previousSessionStep =
      std::to_underlying(FirstRunLiveActivityStep::kDefaultBrowserPromo);
  ScreenProvider* ineligible_provider = [[ScreenProvider alloc]
      initWithScreens:{ScreenType::kSignIn, ScreenType::kChoice,
                       ScreenType::kDefaultBrowserPromo,
                       ScreenType::kStepsCompleted}];
  FirstRunLiveActivityHelper* helper = CreateHelper(ineligible_provider);
  [helper start];
  EXPECT_EQ([ineligible_provider nextScreenType], ScreenType::kSignIn);

  [helper didPresentScreen:ScreenType::kSignIn inForeground:YES];
  [helper didEnterBackground];
  EXPECT_EQ(controller_.stageCount, 0);
  EXPECT_EQ(controller_.startCount, 0);
  [helper disconnect];
}

// Tests that `-didPresentScreen:inForeground:` skips staging in the background
// and stages in the foreground, and `-didEnterBackground` starts the staged
// step and updates it when advancing to a later screen.
TEST_F(FirstRunLiveActivityHelperTest,
       StagesInForegroundAndStartsInBackground) {
  ScreenProvider* provider =
      [[ScreenProvider alloc] initWithScreens:EligibleScreens()];
  FirstRunLiveActivityHelper* helper = CreateHelper(provider);
  [helper start];

  [helper didPresentScreen:ScreenType::kSignIn inForeground:NO];
  EXPECT_EQ(controller_.stageCount, 0);

  [helper didPresentScreen:ScreenType::kSignIn inForeground:YES];
  EXPECT_EQ(controller_.stagedStep,
            std::to_underlying(FirstRunLiveActivityStep::kSignIn));
  EXPECT_EQ(controller_.startCount, 0);

  [helper didEnterBackground];
  EXPECT_EQ(controller_.startCount, 1);
  EXPECT_EQ(controller_.startedStep,
            std::to_underlying(FirstRunLiveActivityStep::kSignIn));

  [helper didPresentScreen:ScreenType::kHistorySync inForeground:YES];
  [helper didEnterBackground];
  EXPECT_EQ(controller_.startCount, 2);
  EXPECT_EQ(controller_.startedStep,
            std::to_underlying(FirstRunLiveActivityStep::kHistorySync));
  [helper disconnect];
}

// Tests that presenting a screen resumed from a previous-session Live Activity
// does not re-stage it, while advancing to the next screen stages and starts
// normally.
TEST_F(FirstRunLiveActivityHelperTest,
       SkipsStagingResumedScreenUntilNextScreen) {
  controller_.previousSessionStep =
      std::to_underlying(FirstRunLiveActivityStep::kSignIn);
  ScreenProvider* provider =
      [[ScreenProvider alloc] initWithScreens:EligibleScreens()];
  FirstRunLiveActivityHelper* helper = CreateHelper(provider);
  [helper start];

  [helper didPresentScreen:[provider nextScreenType] inForeground:YES];
  [helper didEnterBackground];
  EXPECT_EQ(controller_.stageCount, 0);
  EXPECT_EQ(controller_.startCount, 0);

  [helper didPresentScreen:[provider nextScreenType] inForeground:YES];
  [helper didEnterBackground];
  EXPECT_EQ(controller_.stageCount, 1);
  EXPECT_EQ(controller_.startCount, 1);
  EXPECT_EQ(controller_.startedStep,
            std::to_underlying(FirstRunLiveActivityStep::kHistorySync));
  [helper disconnect];
}

}  // namespace
