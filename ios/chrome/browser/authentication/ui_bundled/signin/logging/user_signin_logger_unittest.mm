// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/authentication/ui_bundled/signin/logging/user_signin_logger.h"

#import "base/test/metrics/histogram_tester.h"
#import "base/test/metrics/user_action_tester.h"
#import "base/types/expected.h"
#import "components/metrics/profile_metrics_service.h"
#import "components/signin/public/base/signin_metrics.h"
#import "ios/chrome/browser/authentication/ui_bundled/signin/signin_constants.h"
#import "ios/chrome/browser/signin/model/fake_system_identity.h"
#import "ios/chrome/browser/signin/model/system_identity.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

namespace {

using signin_metrics::AccessPoint;
using signin_metrics::PromoAction;

// Number of times each user action recorded by `UserSigninLogger` is expected
// to be emitted.
struct ExpectedUserActionCounts {
  int signin_with_default_sync_settings = 0;
  int undo_signin = 0;
  int interrupt_signin = 0;
  int switch_profile = 0;
  int abort_signin_ui_not_available = 0;

  // Expects that `user_action_tester` recorded each user action the expected
  // number of times.
  void Expect(const base::UserActionTester& user_action_tester) const {
    EXPECT_EQ(signin_with_default_sync_settings,
              user_action_tester.GetActionCount(
                  "Signin_Signin_WithDefaultSyncSettings"));
    EXPECT_EQ(undo_signin,
              user_action_tester.GetActionCount("Signin_Undo_Signin"));
    EXPECT_EQ(interrupt_signin,
              user_action_tester.GetActionCount("Signin_Interrupt_Signin"));
    EXPECT_EQ(switch_profile,
              user_action_tester.GetActionCount("Signin_Switch_Profile"));
    EXPECT_EQ(abort_signin_ui_not_available,
              user_action_tester.GetActionCount(
                  "Signin_Abort_Signin_UINotAvailable"));
  }
};

class UserSigninLoggerTest : public PlatformTest {
 public:
  // PlatformTest:
  void SetUp() override {
    PlatformTest::SetUp();
    logger_ = [[UserSigninLogger alloc]
          initWithAccessPoint:AccessPoint::kSettings
                  promoAction:PromoAction::PROMO_ACTION_WITH_DEFAULT
        profileMetricsService:&profile_metrics_service_];
  }

 protected:
  // Member declaration order is significant for reverse-order destruction:
  // `profile_metrics_service_` must outlive `logger_`, which holds a non-owning
  // pointer to it.
  metrics::ProfileMetricsService profile_metrics_service_;
  UserSigninLogger* logger_;
};

// Tests that `-logSigninStarted` records the started histograms for the
// configured `accessPoint` and `promoAction`.
TEST_F(UserSigninLoggerTest, LogSigninStarted) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;

  EXPECT_EQ(AccessPoint::kSettings, logger_.accessPoint);
  EXPECT_EQ(PromoAction::PROMO_ACTION_WITH_DEFAULT, logger_.promoAction);
  EXPECT_EQ(&profile_metrics_service_, logger_.profileMetricsService);

  [logger_ logSigninStarted];

  histogram_tester.ExpectUniqueSample("Signin.SignIn.Started",
                                      AccessPoint::kSettings, 1);
  histogram_tester.ExpectUniqueSample("Signin.SigninStartedAccessPoint",
                                      AccessPoint::kSettings, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.SigninStartedAccessPoint.WithDefault", AccessPoint::kSettings, 1);
  ExpectedUserActionCounts().Expect(user_action_tester);
}

// Tests that `-logSigninCompletedWithResult:addedAccount:` records the
// completed histograms and `Signin_Signin_WithDefaultSyncSettings` user action
// when sign-in succeeds.
TEST_F(UserSigninLoggerTest, LogSigninCompletedSucceeded) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;

  id<SystemIdentity> identity = [FakeSystemIdentity fakeIdentity1];
  [logger_ logSigninCompletedWithResult:base::ok(identity) addedAccount:NO];

  histogram_tester.ExpectUniqueSample("Signin.SigninCompletedAccessPoint",
                                      AccessPoint::kSettings, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.SigninCompletedAccessPoint.WithDefault", AccessPoint::kSettings,
      1);
  ExpectedUserActionCounts{.signin_with_default_sync_settings = 1}.Expect(
      user_action_tester);
}

// Tests that `-logSigninCompletedWithResult:addedAccount:` records the
// `Signin_Undo_Signin` user action when canceled by the user.
TEST_F(UserSigninLoggerTest, LogSigninCompletedCanceledByUser) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;

  [logger_
      logSigninCompletedWithResult:base::unexpected(
                                       SigninCoordinatorResultCanceledByUser)
                      addedAccount:NO];

  histogram_tester.ExpectTotalCount("Signin.SigninCompletedAccessPoint", 0);
  ExpectedUserActionCounts{.undo_signin = 1}.Expect(user_action_tester);
}

// Tests that `-logSigninCompletedWithResult:addedAccount:` records the
// `Signin_Interrupt_Signin` user action when interrupted or disabled.
TEST_F(UserSigninLoggerTest, LogSigninCompletedInterruptedAndDisabled) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;

  [logger_ logSigninCompletedWithResult:base::unexpected(
                                            SigninCoordinatorResultInterrupted)
                           addedAccount:NO];
  ExpectedUserActionCounts{.interrupt_signin = 1}.Expect(user_action_tester);

  [logger_ logSigninCompletedWithResult:base::unexpected(
                                            SigninCoordinatorResultDisabled)
                           addedAccount:NO];
  ExpectedUserActionCounts{.interrupt_signin = 2}.Expect(user_action_tester);
  histogram_tester.ExpectTotalCount("Signin.SigninCompletedAccessPoint", 0);
}

// Tests that `-logSigninCompletedWithResult:addedAccount:` records the
// corresponding user actions for `SigninCoordinatorProfileSwitch` and
// `SigninCoordinatorUINotAvailable`.
TEST_F(UserSigninLoggerTest, LogSigninCompletedProfileSwitchAndUINotAvailable) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;

  [logger_ logSigninCompletedWithResult:base::unexpected(
                                            SigninCoordinatorProfileSwitch)
                           addedAccount:NO];
  ExpectedUserActionCounts{.switch_profile = 1}.Expect(user_action_tester);

  [logger_ logSigninCompletedWithResult:base::unexpected(
                                            SigninCoordinatorUINotAvailable)
                           addedAccount:NO];
  ExpectedUserActionCounts{.switch_profile = 1,
                           .abort_signin_ui_not_available = 1}
      .Expect(user_action_tester);
  histogram_tester.ExpectTotalCount("Signin.SigninCompletedAccessPoint", 0);
}

}  // namespace
