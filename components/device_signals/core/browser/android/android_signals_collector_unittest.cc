// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/device_signals/core/browser/android/android_signals_collector.h"

#include <optional>
#include <string>
#include <utility>

#include "base/android/android_info.h"
#include "base/android/device_info_test_support.h"
#include "base/containers/enum_set.h"
#include "base/containers/flat_set.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/system/sys_info.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/values.h"
#include "components/device_signals/core/browser/android/mock_os_security_info_provider.h"
#include "components/device_signals/core/browser/browser_utils.h"
#include "components/device_signals/core/browser/os_signals_collector_test_base.h"
#include "components/device_signals/core/browser/signals_types.h"
#include "components/device_signals/core/browser/user_permission_service.h"
#include "components/policy/core/common/cloud/cloud_policy_constants.h"
#include "components/policy/core/common/cloud/cloud_policy_manager.h"
#include "components/policy/core/common/cloud/cloud_policy_util.h"
#include "components/policy/core/common/cloud/mock_cloud_policy_manager.h"
#include "components/policy/core/common/cloud/mock_cloud_policy_store.h"
#include "components/policy/proto/device_management_backend.pb.h"
#include "components/safe_browsing/android/safe_browsing_api_handler_bridge.h"
#include "components/safe_browsing/android/safe_browsing_api_handler_util.h"
#include "components/version_info/version_info.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

using testing::_;
using testing::ContainerEq;
using testing::ElementsAre;
using testing::ElementsAreArray;
using testing::IsEmpty;
using testing::NiceMock;
using testing::Optional;
using testing::Return;
using testing::StrEq;
using testing::StrictMock;

namespace {

using safe_browsing::HasHarmfulAppsResultStatus;
using safe_browsing::VerifyAppsEnabledResult;

constexpr char kHarmfulAppsResultHistogramName[] =
    "Enterprise.DeviceSignals.HarmfulApps.Result";
constexpr char kHarmfulAppsCountHistogramName[] =
    "Enterprise.DeviceSignals.HarmfulApps.Count";
constexpr char kSafetyNetLatencyHistogramName[] =
    "Enterprise.DeviceSignals.SafetyNet.Latency";
constexpr char kCollectionSuccessHistogramName[] =
    "Enterprise.DeviceSignals.Collection.Success";
constexpr char kCollectionFailureHistogramName[] =
    "Enterprise.DeviceSignals.Collection.Failure";
constexpr char kOsSignalsSuccessLatencyHistogramName[] =
    "Enterprise.DeviceSignals.Collection.Success.OsSignals.Latency";
constexpr char kVerifyAppsSuccessLatencyHistogramName[] =
    "Enterprise.DeviceSignals.Collection.Success.VerifyApps.Latency";

constexpr int kSampleHarmfulAppsErrorCode = 123;
constexpr char kFakeDeviceName[] = "Test Device Name";

}  // namespace

namespace device_signals {

class AndroidSignalsCollectorTest : public GenericOsSignalsCollectorTestBase {
 protected:
  void SetUp() override {
    task_environment_ = std::make_unique<content::BrowserTaskEnvironment>();
    GenericOsSignalsCollectorTestBase::SetUp();
    auto mock_os_security_info_provider =
        std::make_unique<NiceMock<MockOsSecurityInfoProvider>>();
    mock_os_security_info_provider_ = mock_os_security_info_provider.get();
    device_cloud_policy_manager_ = mock_browser_cloud_policy_manager_.get();
    signal_collector_ = std::make_unique<AndroidSignalsCollector>(
        base::BindLambdaForTesting([this] { return device_affiliation_ids_; }),
        base::BindLambdaForTesting([this] {
          return TryGetEnrollmentDomain(device_cloud_policy_manager_);
        }),
        std::move(mock_os_security_info_provider));

    SetDeviceSecure(true);
    ON_CALL(*mock_os_security_info_provider_, GetDiskEncryption())
        .WillByDefault(Return(SettingValue::ENABLED));
    SetVerifyAppsResult(VerifyAppsEnabledResult::SUCCESS_NOT_ENABLED);
    SetHarmfulAppsResult(HasHarmfulAppsResultStatus::SUCCESS, 2);
  }

  // Helper function to check a subset of signals that should or should not be
  // collected based on permission.
  void CheckOsSignalsCollected(OsSignalsResponse& response,
                               bool can_collect_pii) {
    CheckSignalsCollected(response, can_collect_pii, kFakeDeviceName);

    EXPECT_EQ(response.os_version, base::SysInfo::OperatingSystemVersion());
    EXPECT_EQ(response.device_model, base::android::android_info::model());
    EXPECT_EQ(response.device_manufacturer,
              base::android::android_info::manufacturer());
    EXPECT_EQ(response.security_patch_ms,
              device_signals::GetSecurityPatchLevelEpoch());
    EXPECT_EQ(response.screen_lock_secured, expected_screen_lock_secured_);
    EXPECT_EQ(response.disk_encryption, SettingValue::ENABLED);
    EXPECT_FALSE(response.os_firewall.has_value());
    EXPECT_THAT(response.device_affiliation_ids,
                ElementsAreArray(device_affiliation_ids_));
  }

  void SetDeviceSecure(bool is_device_secure) {
    ON_CALL(*mock_os_security_info_provider_, IsDeviceSecure())
        .WillByDefault(Return(is_device_secure));
    expected_screen_lock_secured_ =
        is_device_secure ? SettingValue::ENABLED : SettingValue::DISABLED;
  }

  void CheckVerifyAppsSignalsCollected(VerifyAppsSignalsResponse& response) {
    EXPECT_EQ(response.verified_apps_enabled, expected_verify_app_result_);
    EXPECT_EQ(response.has_potentially_harmful_apps,
              GetExpectedHarmfulAppsSignal());

    CheckUmaHistograms();
  }

  void CheckUmaHistograms() {
    histogram_tester_.ExpectUniqueSample(kHarmfulAppsResultHistogramName,
                                         expected_harmful_app_result_, 1);

    if (expected_harmful_app_result_ == HasHarmfulAppsResultStatus::SUCCESS) {
      histogram_tester_.ExpectUniqueSample(kHarmfulAppsCountHistogramName,
                                           expected_harmful_app_count_, 1);
      histogram_tester_.ExpectTotalCount(kSafetyNetLatencyHistogramName, 1);
    } else {
      histogram_tester_.ExpectTotalCount(kHarmfulAppsCountHistogramName, 0);
      histogram_tester_.ExpectTotalCount(kSafetyNetLatencyHistogramName, 0);
    }
  }

  void SetVerifyAppsResult(VerifyAppsEnabledResult result) {
    safe_browsing::SafeBrowsingApiHandlerBridge::GetInstance()
        .SetVerifyAppsEnableResultForTesting(result);
    expected_verify_app_result_ =
        (result == VerifyAppsEnabledResult::SUCCESS_ENABLED ||
         result == VerifyAppsEnabledResult::SUCCESS_ALREADY_ENABLED);
  }

  void SetHarmfulAppsResult(HasHarmfulAppsResultStatus result,
                            int num_of_apps) {
    safe_browsing::SafeBrowsingApiHandlerBridge::GetInstance()
        .SetHarmfulAppsResultForTesting(
            result, num_of_apps,
            result == HasHarmfulAppsResultStatus::SUCCESS
                ? 0
                : kSampleHarmfulAppsErrorCode);
    expected_harmful_app_result_ = result;
    expected_harmful_app_count_ = num_of_apps;
  }

  bool GetExpectedHarmfulAppsSignal() {
    return (expected_harmful_app_result_ ==
                HasHarmfulAppsResultStatus::SUCCESS &&
            expected_harmful_app_count_ != 0);
  }

  // Verifies that exactly one successful collection outcome was recorded for
  // each signal in `signal_names`, and that no failure was recorded.
  void ExpectCollectionSuccessLogged(base::EnumSet<SignalName> signal_names) {
    histogram_tester_.ExpectTotalCount(kCollectionSuccessHistogramName,
                                       signal_names.size());
    for (SignalName signal_name : signal_names) {
      histogram_tester_.ExpectBucketCount(kCollectionSuccessHistogramName,
                                          signal_name, 1);
    }
    histogram_tester_.ExpectTotalCount(
        kOsSignalsSuccessLatencyHistogramName,
        signal_names.Has(SignalName::kOsSignals) ? 1 : 0);
    histogram_tester_.ExpectTotalCount(
        kVerifyAppsSuccessLatencyHistogramName,
        signal_names.Has(SignalName::kVerifyApps) ? 1 : 0);
    histogram_tester_.ExpectTotalCount(kCollectionFailureHistogramName, 0);
  }

  // Verifies that no collection outcome was recorded at all.
  void ExpectNoCollectionOutcomeLogged() { ExpectCollectionSuccessLogged({}); }

  base::android::device_info::ScopedDeviceName scoped_device_name_{
      kFakeDeviceName};
  std::unique_ptr<AndroidSignalsCollector> signal_collector_;
  // Owned by `signal_collector_`.
  raw_ptr<NiceMock<MockOsSecurityInfoProvider>> mock_os_security_info_provider_;
  SettingValue expected_screen_lock_secured_ = SettingValue::UNKNOWN;
  base::flat_set<std::string> device_affiliation_ids_;
  // Read by the enrollment domain callback on every collection. Null when the
  // machine-level policy manager doesn't exist (yet).
  raw_ptr<policy::CloudPolicyManager> device_cloud_policy_manager_;
  bool expected_verify_app_result_;
  HasHarmfulAppsResultStatus expected_harmful_app_result_;
  int expected_harmful_app_count_;
  base::HistogramTester histogram_tester_;
};

// Test that runs a sanity check on the set of signals supported by this
// collector. Will need to be updated if new signals become supported.
TEST_F(AndroidSignalsCollectorTest, SupportedSignalNames) {
  const base::EnumSet<SignalName> supported_signals{SignalName::kOsSignals,
                                                    SignalName::kVerifyApps};
  EXPECT_EQ(signal_collector_->GetSupportedSignalNames(), supported_signals);
}

// Happy path test case for OS signals collection with full permission.
TEST_F(AndroidSignalsCollectorTest, GetOsSignals_Success) {
  SetFakeBrowserPolicyData();
  device_affiliation_ids_ = {"id1", "id2"};

  SignalsAggregationRequest empty_request;
  SignalsAggregationResponse response;
  base::RunLoop run_loop;
  signal_collector_->GetSignal(SignalName::kOsSignals, UserPermission::kGranted,
                               empty_request, response, run_loop.QuitClosure());
  run_loop.Run();

  ASSERT_FALSE(response.top_level_error.has_value());
  ASSERT_TRUE(response.os_signals_response);
  CheckOsSignalsCollected(response.os_signals_response.value(),
                          /*can_collect_pii=*/true);
  ExpectCollectionSuccessLogged({SignalName::kOsSignals});
}

// Tests that disabling `policy::kReportAndroidMachineName` reverts
// `display_name` to `base::android::device_info::device_name()` (returning the
// custom device name when set, and `""` rather than `Build.MODEL` when unset).
TEST_F(AndroidSignalsCollectorTest, GetOsSignalsKillSwitchDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(policy::kReportAndroidMachineName);
  SetFakeBrowserPolicyData();

  {
    SignalsAggregationRequest empty_request;
    SignalsAggregationResponse response;
    base::RunLoop run_loop;
    signal_collector_->GetSignal(SignalName::kOsSignals,
                                 UserPermission::kGranted, empty_request,
                                 response, run_loop.QuitClosure());
    run_loop.Run();

    ASSERT_FALSE(response.top_level_error.has_value());
    ASSERT_TRUE(response.os_signals_response);
    CheckOsSignalsCollected(response.os_signals_response.value(),
                            /*can_collect_pii=*/true);
  }

  {
    base::android::device_info::ScopedDeviceName empty_device_name("");
    SignalsAggregationRequest empty_request;
    SignalsAggregationResponse response;
    base::RunLoop run_loop;
    signal_collector_->GetSignal(SignalName::kOsSignals,
                                 UserPermission::kGranted, empty_request,
                                 response, run_loop.QuitClosure());
    run_loop.Run();

    ASSERT_FALSE(response.top_level_error.has_value());
    ASSERT_TRUE(response.os_signals_response);
    EXPECT_EQ(response.os_signals_response->display_name, "");
  }
}

// Tests that `screen_lock_secured` is DISABLED when the device is not secured.
// The ENABLED case is covered by the default setup in the other OS signals
// tests.
TEST_F(AndroidSignalsCollectorTest, GetOsSignals_ScreenLockNotSecured) {
  SetDeviceSecure(false);

  SignalsAggregationRequest empty_request;
  SignalsAggregationResponse response;
  base::RunLoop run_loop;
  signal_collector_->GetSignal(SignalName::kOsSignals, UserPermission::kGranted,
                               empty_request, response, run_loop.QuitClosure());
  run_loop.Run();

  ASSERT_FALSE(response.top_level_error.has_value());
  ASSERT_TRUE(response.os_signals_response);
  EXPECT_EQ(response.os_signals_response->screen_lock_secured,
            SettingValue::DISABLED);
  ExpectCollectionSuccessLogged({SignalName::kOsSignals});
}

// Tests that `disk_encryption` is DISABLED when the storage is not encrypted.
// The ENABLED case is covered by the default setup in the other OS signals
// tests, and the mapping from the Android status by DeviceSignalsUtilsTest.
TEST_F(AndroidSignalsCollectorTest, GetOsSignals_DiskNotEncrypted) {
  ON_CALL(*mock_os_security_info_provider_, GetDiskEncryption())
      .WillByDefault(Return(SettingValue::DISABLED));

  SignalsAggregationRequest empty_request;
  SignalsAggregationResponse response;
  base::RunLoop run_loop;
  signal_collector_->GetSignal(SignalName::kOsSignals, UserPermission::kGranted,
                               empty_request, response, run_loop.QuitClosure());
  run_loop.Run();

  ASSERT_FALSE(response.top_level_error.has_value());
  ASSERT_TRUE(response.os_signals_response);
  EXPECT_EQ(response.os_signals_response->disk_encryption,
            SettingValue::DISABLED);
}

// Happy path test case for VerifyApps signals collection with full permission.
TEST_F(AndroidSignalsCollectorTest, GetVerifyApps_Success) {
  SetFakeBrowserPolicyData();
  // Test when verify apps is enabled.
  SetVerifyAppsResult(VerifyAppsEnabledResult::SUCCESS_ENABLED);
  // Test when harmful apps detection fails.
  SetHarmfulAppsResult(HasHarmfulAppsResultStatus::LOCAL_FAILURE, 0);

  SignalsAggregationRequest empty_request;
  SignalsAggregationResponse response;
  base::RunLoop run_loop;
  signal_collector_->GetSignal(SignalName::kVerifyApps,
                               UserPermission::kGranted, empty_request,
                               response, run_loop.QuitClosure());
  run_loop.Run();

  ASSERT_FALSE(response.top_level_error.has_value());
  ASSERT_TRUE(response.verify_apps_signals_response);
  CheckVerifyAppsSignalsCollected(
      response.verify_apps_signals_response.value());
  // A SafetyNet failure still yields a response, so the collection itself is
  // recorded as successful.
  ExpectCollectionSuccessLogged({SignalName::kVerifyApps});
}

// Happy path test case for collecting both OS signals and VerifyApps signals.
TEST_F(AndroidSignalsCollectorTest, GetAllSignals_Success) {
  SetFakeBrowserPolicyData();
  // Test when verify apps is enabled.
  SetVerifyAppsResult(VerifyAppsEnabledResult::SUCCESS_ENABLED);
  // Test when harmful apps detection fails.
  SetHarmfulAppsResult(HasHarmfulAppsResultStatus::LOCAL_FAILURE, 0);

  SignalsAggregationRequest empty_request;
  SignalsAggregationResponse response;

  base::RunLoop os_run_loop;
  signal_collector_->GetSignal(SignalName::kOsSignals, UserPermission::kGranted,
                               empty_request, response,
                               os_run_loop.QuitClosure());
  os_run_loop.Run();

  base::RunLoop verify_apps_run_loop;
  signal_collector_->GetSignal(SignalName::kVerifyApps,
                               UserPermission::kGranted, empty_request,
                               response, verify_apps_run_loop.QuitClosure());
  verify_apps_run_loop.Run();

  ASSERT_FALSE(response.top_level_error.has_value());

  ASSERT_TRUE(response.os_signals_response);
  CheckOsSignalsCollected(response.os_signals_response.value(),
                          /*can_collect_pii=*/true);

  ASSERT_TRUE(response.verify_apps_signals_response);
  CheckVerifyAppsSignalsCollected(
      response.verify_apps_signals_response.value());
  ExpectCollectionSuccessLogged(
      {SignalName::kOsSignals, SignalName::kVerifyApps});
}

// Tests that the device affiliation IDs are read on every collection, so that
// machine-level policy changes made after the collector was created are
// reported.
TEST_F(AndroidSignalsCollectorTest,
       GetOsSignals_DeviceAffiliationIdsReadOnEveryCollection) {
  SignalsAggregationRequest empty_request;

  device_affiliation_ids_ = {"id1"};
  SignalsAggregationResponse first_response;
  base::RunLoop first_run_loop;
  signal_collector_->GetSignal(SignalName::kOsSignals, UserPermission::kGranted,
                               empty_request, first_response,
                               first_run_loop.QuitClosure());
  first_run_loop.Run();
  ASSERT_TRUE(first_response.os_signals_response);
  EXPECT_THAT(first_response.os_signals_response->device_affiliation_ids,
              ElementsAre("id1"));

  device_affiliation_ids_.clear();
  SignalsAggregationResponse second_response;
  base::RunLoop second_run_loop;
  signal_collector_->GetSignal(SignalName::kOsSignals, UserPermission::kGranted,
                               empty_request, second_response,
                               second_run_loop.QuitClosure());
  second_run_loop.Run();
  ASSERT_TRUE(second_response.os_signals_response);
  EXPECT_THAT(second_response.os_signals_response->device_affiliation_ids,
              IsEmpty());
}

// Tests that the device enrollment domain is read on every collection, so that
// it is reported once the machine-level policy manager exists, even if that
// manager was created after the collector.
TEST_F(AndroidSignalsCollectorTest,
       GetOsSignals_DeviceEnrollmentDomainReadOnEveryCollection) {
  SetFakeBrowserPolicyData();
  SignalsAggregationRequest empty_request;

  device_cloud_policy_manager_ = nullptr;
  SignalsAggregationResponse first_response;
  base::RunLoop first_run_loop;
  signal_collector_->GetSignal(SignalName::kOsSignals, UserPermission::kGranted,
                               empty_request, first_response,
                               first_run_loop.QuitClosure());
  first_run_loop.Run();
  ASSERT_TRUE(first_response.os_signals_response);
  EXPECT_EQ(first_response.os_signals_response->device_enrollment_domain,
            std::nullopt);

  device_cloud_policy_manager_ = mock_browser_cloud_policy_manager_.get();
  SignalsAggregationResponse second_response;
  base::RunLoop second_run_loop;
  signal_collector_->GetSignal(SignalName::kOsSignals, UserPermission::kGranted,
                               empty_request, second_response,
                               second_run_loop.QuitClosure());
  second_run_loop.Run();
  ASSERT_TRUE(second_response.os_signals_response);
  EXPECT_THAT(second_response.os_signals_response->device_enrollment_domain,
              Optional(StrEq(kFakeBrowserEnrollmentDomain)));
}

// Tests that an unsupported signal is marked as unsupported.
TEST_F(AndroidSignalsCollectorTest, GetOsSignal_Unsupported) {
  SignalName signal_name = SignalName::kAntiVirus;
  SignalsAggregationRequest empty_request;
  SignalsAggregationResponse response;
  base::RunLoop run_loop;
  signal_collector_->GetSignal(signal_name, UserPermission::kGranted,
                               empty_request, response, run_loop.QuitClosure());

  run_loop.Run();

  ASSERT_TRUE(response.top_level_error.has_value());
  EXPECT_EQ(response.top_level_error.value(),
            SignalCollectionError::kUnsupported);
  ExpectNoCollectionOutcomeLogged();
}

// Tests that signal collection, including the device affiliation IDs, is still
// complete even when consent is missing.
TEST_F(AndroidSignalsCollectorTest, GetOsSignals_MissingConsent) {
  SetFakeBrowserPolicyData();
  device_affiliation_ids_ = {"id1"};

  SignalsAggregationRequest empty_request;
  SignalsAggregationResponse response;
  base::RunLoop run_loop;
  signal_collector_->GetSignal(SignalName::kOsSignals,
                               UserPermission::kMissingConsent, empty_request,
                               response, run_loop.QuitClosure());
  run_loop.Run();

  ASSERT_FALSE(response.top_level_error.has_value());
  ASSERT_TRUE(response.os_signals_response);
  CheckOsSignalsCollected(response.os_signals_response.value(),
                          /*can_collect_pii=*/false);
  ExpectCollectionSuccessLogged({SignalName::kOsSignals});
}

// Tests that signal collection is still complete even when consent is missing.
TEST_F(AndroidSignalsCollectorTest, GetVerifyApps_MissingConsent) {
  SetFakeBrowserPolicyData();

  SignalsAggregationRequest empty_request;
  SignalsAggregationResponse response;
  base::RunLoop run_loop;
  signal_collector_->GetSignal(SignalName::kVerifyApps,
                               UserPermission::kMissingConsent, empty_request,
                               response, run_loop.QuitClosure());
  run_loop.Run();

  ASSERT_FALSE(response.top_level_error.has_value());
  ASSERT_TRUE(response.verify_apps_signals_response);
  CheckVerifyAppsSignalsCollected(
      response.verify_apps_signals_response.value());
  ExpectCollectionSuccessLogged({SignalName::kVerifyApps});
}

// Tests that signal collection is halted if permission is not sufficient.
TEST_F(AndroidSignalsCollectorTest, GetOsSignals_MissingUser) {
  SignalsAggregationRequest empty_request;
  SignalsAggregationResponse response;
  base::RunLoop run_loop;
  signal_collector_->GetSignal(SignalName::kOsSignals,
                               UserPermission::kMissingUser, empty_request,
                               response, run_loop.QuitClosure());
  run_loop.Run();

  ASSERT_FALSE(response.top_level_error.has_value());
  ASSERT_FALSE(response.os_signals_response);
  ExpectNoCollectionOutcomeLogged();
}

// Tests that signal collection is halted if permission is not sufficient.
TEST_F(AndroidSignalsCollectorTest, GetVerifyApps_MissingUser) {
  SignalsAggregationRequest empty_request;
  SignalsAggregationResponse response;
  base::RunLoop run_loop;
  signal_collector_->GetSignal(SignalName::kVerifyApps,
                               UserPermission::kMissingUser, empty_request,
                               response, run_loop.QuitClosure());
  run_loop.Run();

  ASSERT_FALSE(response.top_level_error.has_value());
  ASSERT_FALSE(response.verify_apps_signals_response);
  ExpectNoCollectionOutcomeLogged();
}

}  // namespace device_signals
