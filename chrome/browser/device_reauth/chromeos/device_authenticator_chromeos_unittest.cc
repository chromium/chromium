// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/device_reauth/chromeos/device_authenticator_chromeos.h"

#include <utility>

#include "ash/constants/ash_features.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/not_fatal_until.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/gmock_move_support.h"
#include "base/test/gtest_util.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_browser_process_death_test_mixin.h"
#include "components/device_reauth/device_reauth_metrics_util.h"
#include "components/password_manager/core/common/password_manager_pref_names.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/testing_pref_service.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

using ::base::test::RunOnceCallback;
using device_reauth::DeviceAuthenticator;
using device_reauth::ReauthResult;
using ::testing::Return;

class MockSystemAuthenticator : public AuthenticatorChromeOSInterface {
 public:
  MOCK_METHOD(void,
              AuthenticateUser,
              (const std::u16string& message,
               device_reauth::DeviceAuthSource source,
               base::OnceCallback<void(bool)> callback),
              (override));
  MOCK_METHOD(BiometricsStatusChromeOS,
              CheckIfBiometricsAvailable,
              (),
              (override));
  MOCK_METHOD(void,
              CheckIfPinIsAvailable,
              (base::OnceCallback<void(bool)>),
              (override));
};

constexpr base::TimeDelta kAuthValidityPeriod = base::Seconds(60);
constexpr char kHistogramName[] =
    "PasswordManager.ReauthToAccessPasswordInSettings";

class DeviceAuthenticatorChromeOSTest : public testing::Test {
 public:
  DeviceAuthenticatorChromeOSTest()
      : device_authenticator_params_(
            kAuthValidityPeriod,
            device_reauth::DeviceAuthSource::kPasswordManager,
            kHistogramName) {}
  void SetUp() override {
    auto* prefs = static_cast<TestingPrefServiceSimple*>(local_state());

    if (!prefs->FindPreference(
            password_manager::prefs::kHadBiometricsAvailable)) {
      prefs->registry()->RegisterBooleanPref(
          password_manager::prefs::kHadBiometricsAvailable, false);
    }

    if (!prefs->FindPreference(
            password_manager::prefs::kPinAuthenticationAvailableOnChromeOS)) {
      prefs->registry()->RegisterBooleanPref(
          password_manager::prefs::kPinAuthenticationAvailableOnChromeOS,
          false);
    }

    std::unique_ptr<MockSystemAuthenticator> system_authenticator =
        std::make_unique<MockSystemAuthenticator>();
    system_authenticator_ = system_authenticator.get();
    authenticator_ = std::make_unique<DeviceAuthenticatorChromeOS>(
        std::move(system_authenticator), &proxy_, device_authenticator_params_);
  }

  DeviceAuthenticatorChromeOS* authenticator() { return authenticator_.get(); }

  MockSystemAuthenticator& system_authenticator() {
    return *system_authenticator_;
  }

  PrefService* local_state() {
    return TestingBrowserProcess::GetGlobal()->local_state();
  }

  base::test::TaskEnvironment& task_environment() { return task_environment_; }

  base::HistogramTester& histogram_tester() { return histogram_tester_; }

  void ResetAuthenticator() {
    system_authenticator_ = nullptr;
    authenticator_.reset();
  }

  void ExpectAuthenticationAndSetResult(bool result) {
    EXPECT_CALL(system_authenticator(), AuthenticateUser)
        .WillOnce(testing::WithArg<2>([result](auto callback) {
          base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
              FROM_HERE,
              base::BindOnce(std::move(callback), /*auth_succeeded=*/result));
        }));
  }

 private:
  DeviceAuthenticatorProxy proxy_;
  device_reauth::DeviceAuthParams device_authenticator_params_;
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  std::unique_ptr<DeviceAuthenticatorChromeOS> authenticator_;
  base::HistogramTester histogram_tester_;

  // This is owned by the authenticator.
  raw_ptr<MockSystemAuthenticator> system_authenticator_ = nullptr;
};

// If time that passed since the last successful authentication is smaller than
// kAuthValidityPeriod, no reauthentication is needed.
TEST_F(DeviceAuthenticatorChromeOSTest,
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
TEST_F(DeviceAuthenticatorChromeOSTest, ReauthenticationIfMoreThan60Seconds) {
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
TEST_F(DeviceAuthenticatorChromeOSTest, ReauthenticationIfPreviousFailed) {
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

TEST_F(DeviceAuthenticatorChromeOSTest, RecordSuccessAuthHistogram) {
  ExpectAuthenticationAndSetResult(true);

  authenticator()->AuthenticateWithMessage(
      /*message=*/u"Chrome is trying to show passwords.", base::DoNothing());
  task_environment().RunUntilIdle();

  histogram_tester().ExpectUniqueSample(kHistogramName, ReauthResult::kSuccess,
                                        1);
}

TEST_F(DeviceAuthenticatorChromeOSTest, RecordSkippedAuthHistogram) {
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

TEST_F(DeviceAuthenticatorChromeOSTest, RecordFailAuthHistogram) {
  ExpectAuthenticationAndSetResult(false);

  authenticator()->AuthenticateWithMessage(
      /*message=*/u"Chrome is trying to show passwords.", base::DoNothing());
  task_environment().RunUntilIdle();

  histogram_tester().ExpectUniqueSample(kHistogramName, ReauthResult::kFailure,
                                        1);
}

// Verifies that Cancel() invokes the pending callback with false and ignores a
// subsequent OS completion callback even if a new request starts.
TEST_F(DeviceAuthenticatorChromeOSTest, CancelOngoingAuthentication) {
  base::OnceCallback<void(bool)> first_system_callback;
  base::OnceCallback<void(bool)> second_system_callback;
  EXPECT_CALL(system_authenticator(), AuthenticateUser)
      .WillOnce(MoveArg<2>(&first_system_callback))
      .WillOnce(MoveArg<2>(&second_system_callback));

  base::MockCallback<DeviceAuthenticator::AuthenticateCallback> first_callback;
  authenticator()->AuthenticateWithMessage(
      /*message=*/u"Chrome is trying to show passwords.", first_callback.Get());

  EXPECT_CALL(first_callback, Run(/*auth_succeeded=*/false));
  authenticator()->Cancel();
  testing::Mock::VerifyAndClearExpectations(&first_callback);

  base::MockCallback<DeviceAuthenticator::AuthenticateCallback> second_callback;
  authenticator()->AuthenticateWithMessage(
      /*message=*/u"Chrome is trying to show passwords.",
      second_callback.Get());

  EXPECT_CALL(first_callback, Run).Times(0);
  EXPECT_CALL(second_callback, Run).Times(0);
  std::move(first_system_callback).Run(/*auth_succeeded=*/false);
  testing::Mock::VerifyAndClearExpectations(&second_callback);
  histogram_tester().ExpectTotalCount(kHistogramName, 0);

  EXPECT_CALL(second_callback, Run(/*auth_succeeded=*/true));
  std::move(second_system_callback).Run(/*auth_succeeded=*/true);
  histogram_tester().ExpectUniqueSample(kHistogramName, ReauthResult::kSuccess,
                                        1);
}

// Verifies that Cancel() cancels a pending skipped-authentication task, runs
// the callback with false, and does not record ReauthResult::kSkipped.
TEST_F(DeviceAuthenticatorChromeOSTest, CancelSkippedAuthentication) {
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

  histogram_tester().ExpectBucketCount(kHistogramName, ReauthResult::kSkipped,
                                       0);
}

// Verifies that destroying the authenticator before a posted
// skipped-authentication task runs cancels the task without invoking the
// callback.
TEST_F(DeviceAuthenticatorChromeOSTest,
       DestroyAuthenticatorDropsSkippedAuthTask) {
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

// `DeviceAuthenticatorChromeOSTest::SetUp()` accesses `TestingBrowserProcess`,
// which is not initialized by test listeners in death-test subprocesses.
class DeviceAuthenticatorChromeOSDeathTest
    : public chrome_test_utils::TestingBrowserProcessDeathTestMixin,
      public DeviceAuthenticatorChromeOSTest {};

// Verifies that starting a second authentication while one is already in
// progress hits the non-fatal CHECK and, until M165, is ignored without
// disturbing the pending request.
TEST_F(DeviceAuthenticatorChromeOSDeathTest,
       OverlappingAuthenticationIsIgnoredUntilM165) {
  base::OnceCallback<void(bool)> system_callback;
  EXPECT_CALL(system_authenticator(), AuthenticateUser)
      .WillOnce(MoveArg<2>(&system_callback));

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
  std::move(system_callback).Run(/*auth_succeeded=*/true);
}

// Verifies that destroying the authenticator synchronously from the callback
// invoked by Cancel() is safe and drops the posted skipped-auth task.
TEST_F(DeviceAuthenticatorChromeOSTest, DestroyAuthenticatorInCancelCallback) {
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

  histogram_tester().ExpectBucketCount(kHistogramName, ReauthResult::kSkipped,
                                       0);
}

// Verifies that destroying the authenticator synchronously from the
// skipped-authentication completion callback is safe.
TEST_F(DeviceAuthenticatorChromeOSTest,
       DestroyAuthenticatorInSkippedAuthCallback) {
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

// Test that CacheIfPinIsAvailable correctly calls the authenticator and sets
// the pref.
TEST_F(DeviceAuthenticatorChromeOSTest, CachePinAvailability) {
  EXPECT_CALL(system_authenticator(), CheckIfPinIsAvailable)
      .WillOnce(RunOnceCallback<0>(true));

  // Trigger the caching logic
  DeviceAuthenticatorChromeOS::CacheIfPinIsAvailable(&system_authenticator());

  // Verify the preference was updated in the global local_state
  EXPECT_TRUE(local_state()->GetBoolean(
      password_manager::prefs::kPinAuthenticationAvailableOnChromeOS));
}

// Test checking for screen lock when Biometrics are NOT available but PIN IS
// available.
TEST_F(DeviceAuthenticatorChromeOSTest, CanAuthenticateWithPin) {
  // Biometrics are unavailable
  EXPECT_CALL(system_authenticator(), CheckIfBiometricsAvailable)
      .WillOnce(Return(BiometricsStatusChromeOS::kUnavailable));

  // PIN is available: simulate cached value in global local_state
  local_state()->SetBoolean(
      password_manager::prefs::kPinAuthenticationAvailableOnChromeOS, true);

  // Should return true because PIN is available
  EXPECT_TRUE(authenticator()->CanAuthenticateWithBiometricOrScreenLock());
}

// Test checking for screen lock when neither Biometrics nor PIN are available.
TEST_F(DeviceAuthenticatorChromeOSTest,
       CannotAuthenticateWithoutPinOrBiometrics) {
  // Biometrics are unavailable
  EXPECT_CALL(system_authenticator(), CheckIfBiometricsAvailable)
      .WillOnce(Return(BiometricsStatusChromeOS::kUnavailable));

  // PIN is unavailable: simulate cached value
  local_state()->SetBoolean(
      password_manager::prefs::kPinAuthenticationAvailableOnChromeOS, false);

  // Should return false
  EXPECT_FALSE(authenticator()->CanAuthenticateWithBiometricOrScreenLock());
}

// Verifies that the caching mechanism for BiometricsAvailable works.
struct TestCase {
  const char* description;
  BiometricsStatusChromeOS availability;
  bool expected_result;
  int expected_bucket;
};

class DeviceAuthenticatorChromeOSTestAvailability
    : public DeviceAuthenticatorChromeOSTest,
      public testing::WithParamInterface<TestCase> {
};

TEST_P(DeviceAuthenticatorChromeOSTestAvailability, AvailabilityCheck) {
  TestCase test_case = GetParam();
  SCOPED_TRACE(test_case.description);
  EXPECT_CALL(system_authenticator(), CheckIfBiometricsAvailable)
      .WillOnce(Return(test_case.availability));
  EXPECT_EQ(test_case.expected_result,
            authenticator()->CanAuthenticateWithBiometrics());
  EXPECT_EQ(test_case.expected_result,
            local_state()->GetBoolean(
                password_manager::prefs::kHadBiometricsAvailable));
  histogram_tester().ExpectUniqueSample(
      "PasswordManager.BiometricAvailabilityChromeOS",
      test_case.expected_bucket, 1);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    DeviceAuthenticatorChromeOSTestAvailability,
    ::testing::Values(
        TestCase{
            .description = "kAvailable",
            .availability = BiometricsStatusChromeOS::kAvailable,
            .expected_result = true,
            .expected_bucket = 1,
        },
        TestCase{
            .description = "kUnavailable",
            .availability = BiometricsStatusChromeOS::kUnavailable,
            .expected_result = false,
            .expected_bucket = 2,

        },
        TestCase{
            .description = "kNotConfiguredForUser",
            .availability = BiometricsStatusChromeOS::kNotConfiguredForUser,
            .expected_result = false,
            .expected_bucket = 3,
        }));
}  // namespace
