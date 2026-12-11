// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/device_reauth/win/device_authenticator_win.h"

#include <memory>
#include <string>
#include <utility>

#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/not_fatal_until.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/gtest_util.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "chrome/browser/device_reauth/chrome_device_authenticator_factory.h"
#include "chrome/test/base/testing_browser_process.h"
#include "components/device_reauth/device_authenticator.h"
#include "components/device_reauth/device_reauth_metrics_util.h"
#include "components/password_manager/core/browser/features/password_features.h"
#include "components/password_manager/core/common/password_manager_pref_names.h"
#include "components/prefs/pref_service.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

using device_reauth::DeviceAuthenticator;
using device_reauth::ReauthResult;
using testing::_;
using testing::Return;

constexpr base::TimeDelta kAuthValidityPeriod = base::Seconds(60);
constexpr char kHistogramName[] =
    "PasswordManager.ReauthToAccessPasswordInSettings";

class MockSystemAuthenticator : public AuthenticatorWinInterface {
 public:
  MOCK_METHOD(void,
              AuthenticateUser,
              (const std::u16string& message,
               base::OnceCallback<void(bool)> callback),
              (override));
  MOCK_METHOD(void,
              CheckIfBiometricsAvailable,
              (AvailabilityCallback callback),
              (override));
  MOCK_METHOD(bool, CanAuthenticateWithScreenLock, (), (override));
};

class DeviceAuthenticatorWinTest : public testing::Test {
 public:
  DeviceAuthenticatorWinTest()
      : device_authenticator_params_(
            kAuthValidityPeriod,
            device_reauth::DeviceAuthSource::kPasswordManager,
            kHistogramName) {}
  void SetUp() override {
    std::unique_ptr<MockSystemAuthenticator> system_authenticator =
        std::make_unique<MockSystemAuthenticator>();
    system_authenticator_ = system_authenticator.get();
    authenticator_ = std::make_unique<DeviceAuthenticatorWin>(
        std::move(system_authenticator), &proxy_, device_authenticator_params_);
  }

  DeviceAuthenticatorWin* authenticator() { return authenticator_.get(); }

  MockSystemAuthenticator& system_authenticator() {
    return *system_authenticator_;
  }

  base::test::TaskEnvironment& task_environment() { return task_environment_; }

  PrefService* local_state() {
    return TestingBrowserProcess::GetGlobal()->local_state();
  }

  base::HistogramTester& histogram_tester() { return histogram_tester_; }

  void ResetAuthenticator() {
    system_authenticator_ = nullptr;
    authenticator_.reset();
  }

  void ExpectAuthenticationAndSetResult(bool result) {
    EXPECT_CALL(system_authenticator(), AuthenticateUser)
        .WillOnce(testing::WithArg<1>([result](auto callback) {
          base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
              FROM_HERE,
              base::BindOnce(std::move(callback), /*auth_succeeded=*/result));
        }));
  }

 private:
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  DeviceAuthenticatorProxy proxy_;
  std::unique_ptr<DeviceAuthenticatorWin> authenticator_;
  device_reauth::DeviceAuthParams device_authenticator_params_;
  base::HistogramTester histogram_tester_;

  // This is owned by the authenticator.
  raw_ptr<MockSystemAuthenticator> system_authenticator_ = nullptr;
};

// If time that passed since the last successful authentication is smaller than
// kAuthValidityPeriod, no reauthentication is needed.
TEST_F(DeviceAuthenticatorWinTest,
       NoReauthenticationIfLessThanAuthValidityPeriod) {
  ExpectAuthenticationAndSetResult(true);
  authenticator()->AuthenticateWithMessage(
      /*message=*/u"Chrome is trying to show passwords.", base::DoNothing());

  // The delay is smaller than kAuthValidityPeriod there shouldn't be
  // another prompt, so the auth should be reported as successful.
  task_environment().FastForwardBy(kAuthValidityPeriod / 2);

  EXPECT_CALL(system_authenticator(), AuthenticateUser).Times(0);
  base::MockCallback<DeviceAuthenticator::AuthenticateCallback> result_callback;
  EXPECT_CALL(result_callback, Run(/*auth_succeeded=*/true));
  authenticator()->AuthenticateWithMessage(
      /*message=*/u"Chrome is trying to show passwords.",
      result_callback.Get());

  task_environment().RunUntilIdle();
}

// If the time since the last reauthentication is greater than
// kAuthValidityPeriod reauthentication is needed.
TEST_F(DeviceAuthenticatorWinTest, ReauthenticationIfMoreThan60Seconds) {
  // Simulate a previous successful authentication
  ExpectAuthenticationAndSetResult(true);
  authenticator()->AuthenticateWithMessage(
      /*message=*/u"Chrome is trying to show passwords.", base::DoNothing());

  task_environment().FastForwardBy(kAuthValidityPeriod * 2);

  // The next call to `Authenticate()` should re-trigger an authentication.
  ExpectAuthenticationAndSetResult(false);
  base::MockCallback<DeviceAuthenticator::AuthenticateCallback> result_callback;
  EXPECT_CALL(result_callback, Run(/*auth_succeeded=*/false));
  authenticator()->AuthenticateWithMessage(
      /*message=*/u"Chrome is trying to show passwords.",
      result_callback.Get());

  task_environment().RunUntilIdle();
}

// If previous authentication failed, kAuthValidityPeriod isn't started and
// reauthentication will be needed.
TEST_F(DeviceAuthenticatorWinTest, ReauthenticationIfPreviousFailed) {
  ExpectAuthenticationAndSetResult(false);
  authenticator()->AuthenticateWithMessage(
      /*message=*/u"Chrome is trying to show passwords.", base::DoNothing());
  task_environment().RunUntilIdle();

  // The next call to `Authenticate()` should re-trigger an authentication.
  ExpectAuthenticationAndSetResult(true);
  base::MockCallback<DeviceAuthenticator::AuthenticateCallback> result_callback;
  EXPECT_CALL(result_callback, Run(/*auth_succeeded=*/true));
  authenticator()->AuthenticateWithMessage(
      /*message=*/u"Chrome is trying to show passwords.",
      result_callback.Get());

  task_environment().RunUntilIdle();
}

// Checks if CanAuthenticateWithBiometrics returns a valid pref value.
TEST_F(DeviceAuthenticatorWinTest, CanAuthenticateWithBiometrics) {
  local_state()->SetBoolean(password_manager::prefs::kIsBiometricAvailable,
                            true);
  EXPECT_TRUE(authenticator()->CanAuthenticateWithBiometrics());

  local_state()->SetBoolean(password_manager::prefs::kIsBiometricAvailable,
                            false);
  EXPECT_FALSE(authenticator()->CanAuthenticateWithBiometrics());
}

// Checks if CanAuthenticateWithBiometricOrScreenLock returns the correct
// response based on whether biometric or screen lock is available.
TEST_F(DeviceAuthenticatorWinTest, CanAuthenticateWithBiometricOrScreenLock) {
  local_state()->SetBoolean(password_manager::prefs::kIsBiometricAvailable,
                            true);
  EXPECT_TRUE(authenticator()->CanAuthenticateWithBiometricOrScreenLock());

  local_state()->SetBoolean(password_manager::prefs::kIsBiometricAvailable,
                            false);
  ON_CALL(system_authenticator(), CanAuthenticateWithScreenLock)
      .WillByDefault(testing::Return(true));
  EXPECT_TRUE(authenticator()->CanAuthenticateWithBiometricOrScreenLock());

  ON_CALL(system_authenticator(), CanAuthenticateWithScreenLock)
      .WillByDefault(testing::Return(false));
  EXPECT_FALSE(authenticator()->CanAuthenticateWithBiometricOrScreenLock());
}

TEST_F(DeviceAuthenticatorWinTest, RecordSuccessAuthHistogram) {
  ExpectAuthenticationAndSetResult(true);

  authenticator()->AuthenticateWithMessage(
      /*message=*/u"Chrome is trying to show passwords.", base::DoNothing());
  task_environment().RunUntilIdle();

  histogram_tester().ExpectUniqueSample(kHistogramName, ReauthResult::kSuccess,
                                        1);
}

TEST_F(DeviceAuthenticatorWinTest, RecordSkippedAuthHistogram) {
  ExpectAuthenticationAndSetResult(true);

  authenticator()->AuthenticateWithMessage(
      /*message=*/u"Chrome is trying to show passwords.", base::DoNothing());
  task_environment().RunUntilIdle();
  authenticator()->AuthenticateWithMessage(
      /*message=*/u"Chrome is trying to show passwords.", base::DoNothing());
  task_environment().RunUntilIdle();

  histogram_tester().ExpectBucketCount(kHistogramName, ReauthResult::kSuccess,
                                       1);
  histogram_tester().ExpectBucketCount(kHistogramName, ReauthResult::kSkipped,
                                       1);
}

TEST_F(DeviceAuthenticatorWinTest, RecordFailAuthHistogram) {
  ExpectAuthenticationAndSetResult(false);

  authenticator()->AuthenticateWithMessage(
      /*message=*/u"Chrome is trying to show passwords.", base::DoNothing());
  task_environment().RunUntilIdle();

  histogram_tester().ExpectUniqueSample(kHistogramName, ReauthResult::kFailure,
                                        1);
}

TEST_F(DeviceAuthenticatorWinTest, CancelOngoingAuthentication) {
  base::OnceCallback<void(bool)> system_auth_callback;
  EXPECT_CALL(system_authenticator(), AuthenticateUser)
      .WillOnce(testing::WithArg<1>(
          [&](auto callback) { system_auth_callback = std::move(callback); }));

  base::MockCallback<DeviceAuthenticator::AuthenticateCallback> result_callback;
  authenticator()->AuthenticateWithMessage(
      /*message=*/u"Chrome is trying to show passwords.",
      result_callback.Get());

  EXPECT_CALL(result_callback, Run(/*auth_succeeded=*/false));
  authenticator()->Cancel();

  histogram_tester().ExpectUniqueSample(
      "PasswordManager.AuthenticationStateWin",
      AuthenticationStateWin::kCanceledByChrome, 1);

  // Late OS completion should be ignored and not invoke the callback again or
  // update the auth validity timestamp.
  EXPECT_CALL(result_callback, Run).Times(0);
  std::move(system_auth_callback).Run(/*auth_succeeded=*/true);
  histogram_tester().ExpectTotalCount(kHistogramName, 0);
}

TEST_F(DeviceAuthenticatorWinTest, CancelWithoutOngoingAuthentication) {
  authenticator()->Cancel();

  histogram_tester().ExpectTotalCount("PasswordManager.AuthenticationStateWin",
                                      0);
}

TEST_F(DeviceAuthenticatorWinTest, CancelOngoingAuthenticationFeatureDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      password_manager::features::kDeviceAuthenticatorWinCancel);

  base::OnceCallback<void(bool)> system_auth_callback;
  EXPECT_CALL(system_authenticator(), AuthenticateUser)
      .WillOnce(testing::WithArg<1>(
          [&](auto callback) { system_auth_callback = std::move(callback); }));

  base::MockCallback<DeviceAuthenticator::AuthenticateCallback> result_callback;
  authenticator()->AuthenticateWithMessage(
      /*message=*/u"Chrome is trying to show passwords.",
      result_callback.Get());

  EXPECT_CALL(result_callback, Run).Times(0);
  authenticator()->Cancel();

  histogram_tester().ExpectTotalCount("PasswordManager.AuthenticationStateWin",
                                      0);

  EXPECT_CALL(result_callback, Run(/*auth_succeeded=*/true));
  std::move(system_auth_callback).Run(/*auth_succeeded=*/true);
}

// Verifies that calling Cancel() while a skipped-authentication task is pending
// invokes the callback with false, skips recording kCanceledByChrome and
// kSkipped, and ignores the posted task when it runs.
TEST_F(DeviceAuthenticatorWinTest, CancelSkippedAuthentication) {
  ExpectAuthenticationAndSetResult(true);
  authenticator()->AuthenticateWithMessage(
      /*message=*/u"Chrome is trying to show passwords.", base::DoNothing());
  task_environment().RunUntilIdle();
  testing::Mock::VerifyAndClearExpectations(&system_authenticator());

  EXPECT_CALL(system_authenticator(), AuthenticateUser).Times(0);
  base::MockCallback<DeviceAuthenticator::AuthenticateCallback> result_callback;
  authenticator()->AuthenticateWithMessage(
      /*message=*/u"Chrome is trying to show passwords.",
      result_callback.Get());

  EXPECT_CALL(result_callback, Run(/*auth_succeeded=*/false));
  authenticator()->Cancel();
  testing::Mock::VerifyAndClearExpectations(&result_callback);

  EXPECT_CALL(result_callback, Run).Times(0);
  task_environment().RunUntilIdle();

  histogram_tester().ExpectTotalCount("PasswordManager.AuthenticationStateWin",
                                      0);
  histogram_tester().ExpectBucketCount(kHistogramName, ReauthResult::kSkipped,
                                       0);
}

// Verifies that when kDeviceAuthenticatorWinCancel is disabled, Cancel() is a
// no-op for a pending skipped-authentication task and the task still invokes
// the callback with true and records kSkipped.
TEST_F(DeviceAuthenticatorWinTest, CancelSkippedAuthenticationFeatureDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      password_manager::features::kDeviceAuthenticatorWinCancel);

  ExpectAuthenticationAndSetResult(true);
  authenticator()->AuthenticateWithMessage(
      /*message=*/u"Chrome is trying to show passwords.", base::DoNothing());
  task_environment().RunUntilIdle();
  testing::Mock::VerifyAndClearExpectations(&system_authenticator());

  EXPECT_CALL(system_authenticator(), AuthenticateUser).Times(0);
  base::MockCallback<DeviceAuthenticator::AuthenticateCallback> result_callback;
  authenticator()->AuthenticateWithMessage(
      /*message=*/u"Chrome is trying to show passwords.",
      result_callback.Get());

  EXPECT_CALL(result_callback, Run).Times(0);
  authenticator()->Cancel();
  testing::Mock::VerifyAndClearExpectations(&result_callback);

  EXPECT_CALL(result_callback, Run(/*auth_succeeded=*/true));
  task_environment().RunUntilIdle();

  histogram_tester().ExpectTotalCount("PasswordManager.AuthenticationStateWin",
                                      0);
  histogram_tester().ExpectBucketCount(kHistogramName, ReauthResult::kSkipped,
                                       1);
}

// Verifies that destroying the authenticator before a posted
// skipped-authentication task runs cancels the task without invoking the
// callback.
TEST_F(DeviceAuthenticatorWinTest, DestroyAuthenticatorDropsSkippedAuthTask) {
  ExpectAuthenticationAndSetResult(true);
  authenticator()->AuthenticateWithMessage(
      /*message=*/u"Chrome is trying to show passwords.", base::DoNothing());
  task_environment().RunUntilIdle();
  testing::Mock::VerifyAndClearExpectations(&system_authenticator());

  EXPECT_CALL(system_authenticator(), AuthenticateUser).Times(0);
  base::MockCallback<DeviceAuthenticator::AuthenticateCallback> result_callback;
  authenticator()->AuthenticateWithMessage(
      /*message=*/u"Chrome is trying to show passwords.",
      result_callback.Get());

  EXPECT_CALL(result_callback, Run).Times(0);
  ResetAuthenticator();
  task_environment().RunUntilIdle();

  histogram_tester().ExpectBucketCount(kHistogramName, ReauthResult::kSkipped,
                                       0);
}

using DeviceAuthenticatorWinDeathTest = DeviceAuthenticatorWinTest;

// Verifies that starting a second authentication while one is already in
// progress hits the non-fatal CHECK and, until M165, is ignored without
// disturbing the pending request.
TEST_F(DeviceAuthenticatorWinDeathTest,
       OverlappingAuthenticationIsIgnoredUntilM165) {
  base::OnceCallback<void(bool)> system_auth_callback;
  EXPECT_CALL(system_authenticator(), AuthenticateUser)
      .WillOnce(testing::WithArg<1>(
          [&system_auth_callback](base::OnceCallback<void(bool)> callback) {
            system_auth_callback = std::move(callback);
          }));

  base::MockCallback<DeviceAuthenticator::AuthenticateCallback> first_callback;
  authenticator()->AuthenticateWithMessage(
      /*message=*/u"Chrome is trying to show passwords.", first_callback.Get());
  testing::Mock::VerifyAndClearExpectations(&system_authenticator());

  EXPECT_CHECK_DEATH(
      authenticator()->AuthenticateWithMessage(
          /*message=*/u"Chrome is trying to show passwords.",
          base::DoNothing()),
      base::NotFatalUntil::M165, UNTIL_THEN({
        EXPECT_CALL(system_authenticator(), AuthenticateUser).Times(0);
        base::MockCallback<DeviceAuthenticator::AuthenticateCallback>
            second_callback;
        EXPECT_CALL(second_callback, Run).Times(0);
        authenticator()->AuthenticateWithMessage(
            /*message=*/u"Chrome is trying to show passwords.",
            second_callback.Get());
      }));

  EXPECT_CALL(first_callback, Run(/*auth_succeeded=*/true));
  std::move(system_auth_callback).Run(/*auth_succeeded=*/true);
}

// Verifies that destroying the authenticator synchronously from the callback
// invoked by Cancel() is safe and drops the posted skipped-auth task.
TEST_F(DeviceAuthenticatorWinTest, DestroyAuthenticatorInCancelCallback) {
  ExpectAuthenticationAndSetResult(true);
  authenticator()->AuthenticateWithMessage(
      /*message=*/u"Chrome is trying to show passwords.", base::DoNothing());
  task_environment().RunUntilIdle();
  testing::Mock::VerifyAndClearExpectations(&system_authenticator());

  EXPECT_CALL(system_authenticator(), AuthenticateUser).Times(0);
  base::MockCallback<DeviceAuthenticator::AuthenticateCallback> result_callback;
  EXPECT_CALL(result_callback, Run(/*auth_succeeded=*/false)).WillOnce([this] {
    ResetAuthenticator();
  });
  authenticator()->AuthenticateWithMessage(
      /*message=*/u"Chrome is trying to show passwords.",
      result_callback.Get());

  authenticator()->Cancel();
  task_environment().RunUntilIdle();

  histogram_tester().ExpectTotalCount("PasswordManager.AuthenticationStateWin",
                                      0);
  histogram_tester().ExpectBucketCount(kHistogramName, ReauthResult::kSkipped,
                                       0);
}

// Verifies that destroying the authenticator synchronously from the
// skipped-authentication completion callback is safe.
TEST_F(DeviceAuthenticatorWinTest, DestroyAuthenticatorInSkippedAuthCallback) {
  ExpectAuthenticationAndSetResult(true);
  authenticator()->AuthenticateWithMessage(
      /*message=*/u"Chrome is trying to show passwords.", base::DoNothing());
  task_environment().RunUntilIdle();
  testing::Mock::VerifyAndClearExpectations(&system_authenticator());

  EXPECT_CALL(system_authenticator(), AuthenticateUser).Times(0);
  base::MockCallback<DeviceAuthenticator::AuthenticateCallback> result_callback;
  EXPECT_CALL(result_callback, Run(/*auth_succeeded=*/true)).WillOnce([this] {
    ResetAuthenticator();
  });
  authenticator()->AuthenticateWithMessage(
      /*message=*/u"Chrome is trying to show passwords.",
      result_callback.Get());

  task_environment().RunUntilIdle();

  histogram_tester().ExpectBucketCount(kHistogramName, ReauthResult::kSkipped,
                                       1);
}

// Verifies that the caching mechanism for BiometricsAvailable works.
struct TestCase {
  const char* description;
  BiometricAuthenticationStatusWin availability;
  bool expected_result;
  int expected_bucket;
};

class DeviceAuthenticatorWinTestAvailability
    : public DeviceAuthenticatorWinTest,
      public testing::WithParamInterface<TestCase> {};

TEST_P(DeviceAuthenticatorWinTestAvailability, AvailabilityCheck) {
  TestCase test_case = GetParam();
  SCOPED_TRACE(test_case.description);
  EXPECT_CALL(system_authenticator(), CheckIfBiometricsAvailable)
      .WillOnce(testing::WithArg<0>([&test_case](auto callback) {
        std::move(callback).Run(test_case.availability);
      }));

  DeviceAuthenticatorWin::CacheIfBiometricsAvailable(&system_authenticator());

  EXPECT_EQ(test_case.expected_result,
            authenticator()->CanAuthenticateWithBiometrics());
  EXPECT_EQ(test_case.expected_result,
            local_state()->GetBoolean(
                password_manager::prefs::kHadBiometricsAvailable));
  histogram_tester().ExpectUniqueSample(
      "PasswordManager.BiometricAvailabilityWin", test_case.expected_bucket, 1);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    DeviceAuthenticatorWinTestAvailability,
    ::testing::Values(
        TestCase{
            .description = "kUnknown",
            .availability = BiometricAuthenticationStatusWin::kUnknown,
            .expected_result = false,
            .expected_bucket = 0,
        },
        TestCase{
            .description = "kAvailable",
            .availability = BiometricAuthenticationStatusWin::kAvailable,
            .expected_result = true,
            .expected_bucket = 1,
        },
        TestCase{
            .description = "kDeviceBusy",
            .availability = BiometricAuthenticationStatusWin::kDeviceBusy,
            .expected_result = false,
            .expected_bucket = 2,
        },
        TestCase{
            .description = "kDisabledByPolicy",
            .availability = BiometricAuthenticationStatusWin::kDisabledByPolicy,
            .expected_result = false,
            .expected_bucket = 3,
        },
        TestCase{
            .description = "kDeviceNotPresent",
            .availability = BiometricAuthenticationStatusWin::kDeviceNotPresent,
            .expected_result = false,
            .expected_bucket = 4,
        },
        TestCase{
            .description = "kNotConfiguredForUser",
            .availability =
                BiometricAuthenticationStatusWin::kNotConfiguredForUser,
            .expected_result = false,
            .expected_bucket = 5,
        }));

}  // namespace
