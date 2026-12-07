// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/authentication/ui_bundled/signin/logging/first_run_signin_logger.h"

#import "base/test/metrics/histogram_tester.h"
#import "base/test/metrics/user_action_tester.h"
#import "components/metrics/profile_metrics_service.h"
#import "components/signin/public/base/signin_metrics.h"
#import "ios/chrome/browser/first_run/model/first_run_metrics.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

namespace {

using signin_metrics::AccessPoint;
using signin_metrics::PromoAction;

class FirstRunSigninLoggerTest : public PlatformTest {
 protected:
  metrics::ProfileMetricsService profile_metrics_service_;
};

// Expects that the first-run sign-in start histograms and user action for
// `AccessPoint::kStartPage` were each recorded exactly once.
void ExpectSigninStartedRecordedOnce(
    const base::HistogramTester& histogram_tester,
    const base::UserActionTester& user_action_tester) {
  histogram_tester.ExpectUniqueSample("Signin.SignIn.Started",
                                      AccessPoint::kStartPage, 1);
  histogram_tester.ExpectUniqueSample("Signin.SigninStartedAccessPoint",
                                      AccessPoint::kStartPage, 1);
  histogram_tester.ExpectUniqueSample(first_run::kFirstRunStageHistogram,
                                      first_run::kWelcomeAndSigninScreenStart,
                                      1);
  EXPECT_EQ(1,
            user_action_tester.GetActionCount("Signin_Signin_FromStartPage"));
}

// Tests that `-logSigninStarted` records the first-run sign-in start histograms
// and user action only once even if called multiple times.
TEST_F(FirstRunSigninLoggerTest, LogSigninStartedRecordsOnce) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;
  FirstRunSigninLogger* logger = [[FirstRunSigninLogger alloc]
        initWithAccessPoint:AccessPoint::kStartPage
                promoAction:PromoAction::PROMO_ACTION_NO_SIGNIN_PROMO
      profileMetricsService:&profile_metrics_service_];

  [logger logSigninStarted];
  ExpectSigninStartedRecordedOnce(histogram_tester, user_action_tester);

  [logger logSigninStarted];
  ExpectSigninStartedRecordedOnce(histogram_tester, user_action_tester);
}

}  // namespace
