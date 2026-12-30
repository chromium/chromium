// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/supervised_user/core/browser/supervised_user_session_metrics_helper.h"

#include "base/test/metrics/histogram_tester.h"
#include "base/test/task_environment.h"
#include "components/metrics/profile_metrics_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/account_capabilities_test_mutator.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/supervised_user/core/browser/device_parental_controls.h"
#include "components/supervised_user/core/common/supervised_user_constants.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace supervised_user {
namespace {

constexpr char kEmail[] = "name@gmail.com";

class FakeDeviceParentalControls : public DeviceParentalControls {
 public:
  // DeviceParentalControls:
  bool IsIncognitoModeDisabled() const override { return enabled_; }
  bool IsSafeSearchForced() const override { return enabled_; }
  bool IsWebFilteringEnabled() const override { return enabled_; }
  bool IsEnabled() const override { return enabled_; }

  void SetEnabled(bool enabled) { enabled_ = enabled; }

 private:
  bool enabled_ = false;
};

class SupervisedUserSessionMetricsHelperTest : public ::testing::Test {
 protected:
  void SignInAccount(bool is_subject_to_parental_controls) {
    signin::IdentityManager* identity_manager =
        identity_test_env_.identity_manager();
    AccountInfo account_info =
        identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin)
            ? identity_manager->FindExtendedAccountInfo(
                  identity_manager->GetPrimaryAccountInfo(
                      signin::ConsentLevel::kSignin))
            : identity_test_env_.MakePrimaryAccountAvailable(
                  kEmail, signin::ConsentLevel::kSignin);
    AccountCapabilitiesTestMutator mutator(&account_info);
    mutator.set_is_subject_to_parental_controls(
        is_subject_to_parental_controls);
    identity_test_env_.UpdateAccountInfoForAccount(account_info);
  }

  base::test::TaskEnvironment task_environment_;
  signin::IdentityTestEnvironment identity_test_env_;
};

TEST_F(SupervisedUserSessionMetricsHelperTest,
       RecordAccountSupervisionStateNoOpsWhenNullOrUnknown) {
  metrics::ProfileMetricsService profile_metrics_service(/*context=*/0);
  base::HistogramTester histogram_tester;

  EXPECT_FALSE(RecordAccountSupervisionState(/*identity_manager=*/nullptr,
                                             &profile_metrics_service));
  identity_test_env_.MakePrimaryAccountAvailable(kEmail,
                                                 signin::ConsentLevel::kSignin);
  EXPECT_FALSE(RecordAccountSupervisionState(
      identity_test_env_.identity_manager(), &profile_metrics_service));

  histogram_tester.ExpectTotalCount(kSupervisedByAccountHistogramName, 0);
  histogram_tester.ExpectTotalCount(
      "SupervisedUsers.SupervisedByAccount.Profile0", 0);
}

TEST_F(SupervisedUserSessionMetricsHelperTest,
       RecordAccountSupervisionStateEmitsUnsupervisedForSignedOutAndAdult) {
  metrics::ProfileMetricsService profile_metrics_service(/*context=*/1);
  base::HistogramTester histogram_tester;

  EXPECT_TRUE(RecordAccountSupervisionState(
      identity_test_env_.identity_manager(), &profile_metrics_service));
  SignInAccount(/*is_subject_to_parental_controls=*/false);
  EXPECT_TRUE(RecordAccountSupervisionState(
      identity_test_env_.identity_manager(), &profile_metrics_service));

  histogram_tester.ExpectUniqueSample(kSupervisedByAccountHistogramName,
                                      AccountSupervisionState::kUnsupervised,
                                      2);
  histogram_tester.ExpectUniqueSample(
      "SupervisedUsers.SupervisedByAccount.Profile1",
      AccountSupervisionState::kUnsupervised, 2);
}

TEST_F(SupervisedUserSessionMetricsHelperTest,
       RecordAccountSupervisionStateEmitsBaseAndProfileSuffixWhenProvided) {
  metrics::ProfileMetricsService profile_metrics_service(/*context=*/1);
  SignInAccount(/*is_subject_to_parental_controls=*/true);

  base::HistogramTester histogram_tester;
  EXPECT_TRUE(RecordAccountSupervisionState(
      identity_test_env_.identity_manager(), &profile_metrics_service));

  histogram_tester.ExpectUniqueSample(kSupervisedByAccountHistogramName,
                                      AccountSupervisionState::kSupervised, 1);
  histogram_tester.ExpectUniqueSample(
      "SupervisedUsers.SupervisedByAccount.Profile1",
      AccountSupervisionState::kSupervised, 1);
}

TEST_F(SupervisedUserSessionMetricsHelperTest,
       RecordAccountSupervisionStateEmitsBaseOnlyWhenServiceIsNull) {
  base::HistogramTester histogram_tester;
  EXPECT_TRUE(
      RecordAccountSupervisionState(identity_test_env_.identity_manager(),
                                    /*profile_metrics_service=*/nullptr));

  histogram_tester.ExpectUniqueSample(kSupervisedByAccountHistogramName,
                                      AccountSupervisionState::kUnsupervised,
                                      1);
  histogram_tester.ExpectTotalCount(
      "SupervisedUsers.SupervisedByAccount.Profile0", 0);
}

TEST_F(SupervisedUserSessionMetricsHelperTest,
       RecordDeviceSupervisionStateEmitsDisabledAndEnabled) {
  FakeDeviceParentalControls device_parental_controls;
  base::HistogramTester histogram_tester;

  RecordDeviceSupervisionState(device_parental_controls);
  device_parental_controls.SetEnabled(true);
  RecordDeviceSupervisionState(device_parental_controls);

  histogram_tester.ExpectBucketCount(kSupervisedByDeviceHistogramName, false,
                                     1);
  histogram_tester.ExpectBucketCount(kSupervisedByDeviceHistogramName, true, 1);
}

}  // namespace
}  // namespace supervised_user
