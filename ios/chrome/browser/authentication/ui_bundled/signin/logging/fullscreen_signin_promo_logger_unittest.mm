// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/authentication/ui_bundled/signin/logging/fullscreen_signin_promo_logger.h"

#import <Foundation/Foundation.h>

#import "base/memory/raw_ptr.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/metrics/user_action_tester.h"
#import "base/types/expected.h"
#import "components/metrics/profile_metrics_service.h"
#import "components/signin/public/base/signin_metrics.h"
#import "ios/chrome/browser/authentication/ui_bundled/signin/signin_constants.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_manager_ios.h"
#import "ios/chrome/browser/signin/model/chrome_account_manager_service_factory.h"
#import "ios/chrome/browser/signin/model/fake_system_identity.h"
#import "ios/chrome/browser/signin/model/fake_system_identity_manager.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/signin/model/system_identity.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

namespace {

using signin_metrics::AccessPoint;
using signin_metrics::PromoAction;

class FullscreenSigninPromoLoggerTest : public PlatformTest {
 public:
  // Creates a `FullscreenSigninPromoLogger` configured for `profile_`.
  FullscreenSigninPromoLogger* CreateLogger() {
    return [[FullscreenSigninPromoLogger alloc]
          initWithAccessPoint:AccessPoint::kFullscreenSigninPromo
                  promoAction:PromoAction::PROMO_ACTION_NO_SIGNIN_PROMO
              identityManager:IdentityManagerFactory::GetForProfile(profile_)
        accountManagerService:ChromeAccountManagerServiceFactory::GetForProfile(
                                  profile_)
        profileMetricsService:&profile_metrics_service_];
  }

  // Clears all `NSUserDefaults` keys used by the fullscreen sign-in promo.
  void ClearPromoUserDefaults() {
    NSUserDefaults* standard_defaults = [NSUserDefaults standardUserDefaults];
    [standard_defaults removeObjectForKey:kDisplayedSSORecallPromoCountKey];
    [standard_defaults
        removeObjectForKey:kDisplayedSSORecallForMajorVersionKey];
    [standard_defaults removeObjectForKey:kLastShownAccountGaiaIdVersionKey];
    [standard_defaults removeObjectForKey:kSigninPromoViewDisplayCountKey];
  }

  // PlatformTest:
  void SetUp() override {
    PlatformTest::SetUp();
    ClearPromoUserDefaults();
    profile_ =
        profile_manager_.AddProfileWithBuilder(TestProfileIOS::Builder());
  }

  void TearDown() override {
    profile_ = nullptr;
    ClearPromoUserDefaults();
    PlatformTest::TearDown();
  }

 protected:
  // Member declaration order is significant for reverse-order destruction:
  // `task_environment_` and `scoped_testing_local_state_` must outlive
  // `profile_manager_`, which must outlive `profile_`.
  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  TestProfileManagerIOS profile_manager_;
  raw_ptr<TestProfileIOS> profile_;
  metrics::ProfileMetricsService profile_metrics_service_;
};

// Tests that `-logSigninStarted` records the fullscreen sign-in promo
// histograms, user action, and user defaults counters.
TEST_F(FullscreenSigninPromoLoggerTest, LogSigninStarted) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;

  FakeSystemIdentityManager* system_identity_manager =
      FakeSystemIdentityManager::FromSystemIdentityManager(
          GetApplicationContext()->GetSystemIdentityManager());
  system_identity_manager->AddIdentity([FakeSystemIdentity fakeIdentity1]);

  FullscreenSigninPromoLogger* logger = CreateLogger();
  EXPECT_EQ(&profile_metrics_service_, logger.profileMetricsService);

  [logger logSigninStarted];

  EXPECT_EQ(1,
            user_action_tester.GetActionCount("Signin_Signin_FromSigninPromo"));
  histogram_tester.ExpectUniqueSample(kUMASSORecallAccountsAvailable, 1, 1);
  histogram_tester.ExpectUniqueSample(kUMASSORecallPromoSeenCount, 1, 1);
  NSUserDefaults* standard_defaults = [NSUserDefaults standardUserDefaults];
  EXPECT_EQ(1,
            [standard_defaults integerForKey:kDisplayedSSORecallPromoCountKey]);
  EXPECT_EQ(1,
            [standard_defaults integerForKey:kSigninPromoViewDisplayCountKey]);

  [logger disconnect];
}

// Tests that `-logSigninStarted` does not record metrics after `-disconnect`
// has been called.
TEST_F(FullscreenSigninPromoLoggerTest, LogSigninStartedAfterDisconnect) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;

  FullscreenSigninPromoLogger* logger = CreateLogger();
  [logger disconnect];
  [logger logSigninStarted];

  EXPECT_EQ(0,
            user_action_tester.GetActionCount("Signin_Signin_FromSigninPromo"));
  histogram_tester.ExpectTotalCount(kUMASSORecallAccountsAvailable, 0);
  histogram_tester.ExpectTotalCount(kUMASSORecallPromoSeenCount, 0);
  NSUserDefaults* standard_defaults = [NSUserDefaults standardUserDefaults];
  EXPECT_EQ(0,
            [standard_defaults integerForKey:kDisplayedSSORecallPromoCountKey]);
  EXPECT_EQ(0,
            [standard_defaults integerForKey:kSigninPromoViewDisplayCountKey]);
}

// Tests that `-logSigninCompletedWithResult:addedAccount:` records
// `PromoActionEnabledSSOAccount` when sign-in succeeds with an existing
// account, `PromoActionAddedAnotherAccount` when `addedAccount` is `YES`, and
// `PromoActionDismissed` when canceled by the user.
TEST_F(FullscreenSigninPromoLoggerTest, LogSigninCompleted) {
  base::HistogramTester histogram_tester;
  FullscreenSigninPromoLogger* logger = CreateLogger();
  id<SystemIdentity> identity = [FakeSystemIdentity fakeIdentity1];

  // Simulate the sign-in completing with an existing account.
  [logger logSigninCompletedWithResult:base::ok(identity) addedAccount:NO];
  EXPECT_THAT(histogram_tester.GetAllSamples(kUMASSORecallPromoAction),
              base::BucketsAre(base::Bucket(PromoActionEnabledSSOAccount, 1)));

  // Simulate the sign-in completing with a newly added account.
  [logger logSigninCompletedWithResult:base::ok(identity) addedAccount:YES];
  EXPECT_THAT(
      histogram_tester.GetAllSamples(kUMASSORecallPromoAction),
      base::BucketsAre(base::Bucket(PromoActionEnabledSSOAccount, 1),
                       base::Bucket(PromoActionAddedAnotherAccount, 1)));

  // Simulate the user canceling the sign-in.
  [logger
      logSigninCompletedWithResult:base::unexpected(
                                       SigninCoordinatorResultCanceledByUser)
                      addedAccount:NO];
  EXPECT_THAT(
      histogram_tester.GetAllSamples(kUMASSORecallPromoAction),
      base::BucketsAre(base::Bucket(PromoActionDismissed, 1),
                       base::Bucket(PromoActionEnabledSSOAccount, 1),
                       base::Bucket(PromoActionAddedAnotherAccount, 1)));

  // Simulate non-actionable results, which must not record an action.
  for (SigninCoordinatorResult result :
       {SigninCoordinatorResultInterrupted, SigninCoordinatorResultDisabled,
        SigninCoordinatorUINotAvailable, SigninCoordinatorProfileSwitch}) {
    [logger logSigninCompletedWithResult:base::unexpected(result)
                            addedAccount:NO];
  }
  EXPECT_THAT(
      histogram_tester.GetAllSamples(kUMASSORecallPromoAction),
      base::BucketsAre(base::Bucket(PromoActionDismissed, 1),
                       base::Bucket(PromoActionEnabledSSOAccount, 1),
                       base::Bucket(PromoActionAddedAnotherAccount, 1)));

  [logger disconnect];
}

}  // namespace
