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
#import "ios/chrome/browser/first_run/live_activity/model/first_run_live_activity_service.h"
#import "ios/chrome/browser/first_run/live_activity/public/features.h"
#import "ios/chrome/browser/first_run/live_activity/public/first_run_live_activity_constants.h"
#import "ios/chrome/browser/live_activity/model/fake_live_activity_handler.h"
#import "ios/chrome/browser/live_activity/model/live_activity_service.h"
#import "ios/chrome/browser/live_activity/public/features.h"
#import "ios/chrome/browser/screen/ui_bundled/screen_provider+protected.h"
#import "ios/chrome/browser/screen/ui_bundled/screen_provider.h"
#import "ios/chrome/browser/screen/ui_bundled/screen_type.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "ui/base/device_form_factor.h"

namespace {

// Test subclass allowing unit tests to inject a rehydrated step.
class TestFirstRunLiveActivityService : public FirstRunLiveActivityService {
 public:
  explicit TestFirstRunLiveActivityService(
      LiveActivityService* live_activity_service)
      : FirstRunLiveActivityService(live_activity_service) {}

  void SetRehydratedStep(FirstRunLiveActivityStep step) {
    rehydrated_step_ = step;
  }

  FirstRunLiveActivityStep GetRehydratedStep() override {
    return rehydrated_step_;
  }

 private:
  FirstRunLiveActivityStep rehydrated_step_ = FirstRunLiveActivityStep::kNone;
};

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
    live_activity_service_.emplace([[FakeLiveActivityHandler alloc] init]);
    first_run_live_activity_service_.emplace(&*live_activity_service_);
  }

  void TearDown() override {
    first_run_live_activity_service_->Shutdown();
    first_run_live_activity_service_.reset();
    live_activity_service_->Shutdown();
    live_activity_service_.reset();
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

  // Starts a fresh `FirstRunLiveActivityHelper` with `step` as the rehydrated
  // step and `provider` (defaulting to a fresh `EligibleScreens()` provider),
  // returns the resulting `-nextScreenType`, and disconnects the helper.
  ScreenType StartResumption(FirstRunLiveActivityStep step,
                             ScreenProvider* provider = nil) {
    first_run_live_activity_service_->SetRehydratedStep(step);
    ScreenProvider* active_provider =
        provider ?: [[ScreenProvider alloc] initWithScreens:EligibleScreens()];
    FirstRunLiveActivityHelper* helper = CreateHelper(active_provider);
    [helper start];
    ScreenType next_screen = [active_provider nextScreenType];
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
  std::optional<LiveActivityService> live_activity_service_;
  std::optional<TestFirstRunLiveActivityService>
      first_run_live_activity_service_;
};

// Tests that `-start` skips ahead to each rehydrated post-sign-in step when
// `prefs::kEulaAccepted` and step-specific prerequisites are satisfied.
TEST_F(FirstRunLiveActivityHelperTest,
       StartAdvancesToRehydratedStepWhenPrerequisitesMet) {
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
// there is no rehydrated step, when `kHistorySync` lacks a signed-in account,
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

// Tests that `-start` refuses cold-start resumption on an ineligible screen
// sequence even when prerequisites pass.
TEST_F(FirstRunLiveActivityHelperTest,
       StartRefusesResumptionOnIneligibleScreenSequence) {
  local_state_.SetBoolean(prefs::kEulaAccepted, true);
  ScreenProvider* ineligible_provider = [[ScreenProvider alloc]
      initWithScreens:{ScreenType::kSignIn, ScreenType::kChoice,
                       ScreenType::kDefaultBrowserPromo,
                       ScreenType::kStepsCompleted}];
  EXPECT_EQ(StartResumption(FirstRunLiveActivityStep::kDefaultBrowserPromo,
                            ineligible_provider),
            ScreenType::kSignIn);
}

}  // namespace
