// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/signals/profile_signals_collector.h"

#include <memory>

#include "base/containers/enum_set.h"
#include "base/functional/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "chrome/browser/enterprise/identifiers/profile_id_service_factory.h"
#include "chrome/browser/policy/chrome_browser_policy_connector.h"
#include "chrome/browser/policy/profile_policy_connector.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "components/device_signals/core/browser/signals_types.h"
#include "components/device_signals/core/browser/user_permission_service.h"
#include "components/enterprise/browser/identifiers/profile_id_service.h"
#include "components/enterprise/buildflags/buildflags.h"
#include "components/enterprise/isolated_mode/isolated_mode_features.h"
#include "components/enterprise/isolated_mode/scoped_isolated_mode_override_for_testing.h"
#include "components/policy/core/common/cloud/cloud_external_data_manager.h"
#include "components/policy/core/common/cloud/cloud_policy_core.h"
#include "components/policy/core/common/cloud/cloud_policy_util.h"
#include "components/policy/core/common/cloud/dm_token.h"
#include "components/policy/proto/device_management_backend.pb.h"
#include "components/prefs/pref_service.h"
#include "components/safe_browsing/core/common/safe_browsing_prefs.h"
#include "content/public/test/browser_task_environment.h"
#include "services/network/test/test_network_connection_tracker.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)
#include "base/functional/callback_helpers.h"
#include "chrome/browser/enterprise/connectors/test/deep_scanning_test_utils.h"
#include "chrome/browser/policy/dm_token_utils.h"
#include "components/enterprise/connectors/core/common.h"
#endif  // BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_ANDROID)
#include <tuple>

#include "components/enterprise/connectors/core/features.h"
#endif  // BUILDFLAG(IS_ANDROID)
#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ash/policy/core/browser_policy_connector_ash.h"
#include "chrome/browser/ash/policy/core/user_cloud_policy_manager_ash.h"
#include "chrome/browser/browser_process_platform_part.h"
#include "components/account_id/account_id.h"
#include "components/policy/core/common/cloud/mock_cloud_external_data_manager.h"
#include "components/policy/core/common/cloud/mock_cloud_policy_store.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/test/test_url_loader_factory.h"
#else
#include "components/policy/core/common/cloud/mock_user_cloud_policy_store.h"
#include "components/policy/core/common/cloud/user_cloud_policy_manager.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_WIN)
#include <optional>
#include <string>

#include "chrome/browser/enterprise/signals/app_bound_encryption_test_utils_win.h"
#include "chrome/browser/os_crypt/app_bound_encryption_provider_win.h"
#include "chrome/browser/os_crypt/app_bound_encryption_win.h"
#include "components/device_signals/core/common/signals_features.h"
#include "components/os_crypt/async/browser/key_provider.h"
#endif  // BUILDFLAG(IS_WIN)

namespace device_signals {

namespace {

constexpr char kFakeProfileId[] = "FakeProfileId";

constexpr char kCollectionSuccessHistogram[] =
    "Enterprise.DeviceSignals.Collection.Success";
constexpr char kCollectionFailureHistogram[] =
    "Enterprise.DeviceSignals.Collection.Failure";
constexpr char kBrowserContextSignalsSuccessLatencyHistogram[] =
    "Enterprise.DeviceSignals.Collection.Success.BrowserContextSignals.Latency";

std::unique_ptr<KeyedService> CreateProfileIdService(
    content::BrowserContext* context) {
  return std::make_unique<enterprise::ProfileIdService>(kFakeProfileId);
}

}  // namespace

class ProfileSignalsCollectorUnitTest : public testing::Test {
 protected:
#if BUILDFLAG(IS_WIN)
  explicit ProfileSignalsCollectorUnitTest(
      bool enable_device_trust_signal = false,
      bool enable_reporting_signal = false) {
    scoped_feature_list_.InitWithFeatureStates(
        {{enterprise_signals::features::
              kDeviceTrustAppBoundEncryptionStateSignal,
          enable_device_trust_signal},
         {enterprise_signals::features::kReportAppBoundEncryptionState,
          enable_reporting_signal}});
  }
#elif BUILDFLAG(IS_ANDROID)
  explicit ProfileSignalsCollectorUnitTest(
      bool enable_bulk_data_entry_android = false,
      bool enable_file_attached_android = false) {
    scoped_feature_list_.InitWithFeatureStates(
        {{enterprise_connectors::kEnableBulkDataEntryAndroid,
          enable_bulk_data_entry_android},
         {enterprise_connectors::kEnableFileAttachedEnterpriseScanOnClank,
          enable_file_attached_android}});
  }
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_ANDROID)

  void SetUp() override {
    TestingProfile::Builder builder;
    builder.AddTestingFactory(
        enterprise::ProfileIdServiceFactory::GetInstance(),
        base::BindRepeating(&CreateProfileIdService));
    profile_ = builder.Build();
    collector_ = std::make_unique<ProfileSignalsCollector>(profile_.get());
  }

#if BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)
  void SetAllAnalysisConnectorPolicies() {
    constexpr char kConnectorPolicyValue[] =
        R"({"service_provider": "google", )"
        R"("enable": [{"url_list": ["*"], "tags": ["dlp"]}]})";
    enterprise_connectors::test::SetAnalysisConnector(
        profile_->GetPrefs(), enterprise_connectors::FILE_DOWNLOADED,
        kConnectorPolicyValue);
    enterprise_connectors::test::SetAnalysisConnector(
        profile_->GetPrefs(), enterprise_connectors::FILE_ATTACHED,
        kConnectorPolicyValue);
    enterprise_connectors::test::SetAnalysisConnector(
        profile_->GetPrefs(), enterprise_connectors::BULK_DATA_ENTRY,
        kConnectorPolicyValue);
#if !BUILDFLAG(IS_ANDROID)
    enterprise_connectors::test::SetAnalysisConnector(
        profile_->GetPrefs(), enterprise_connectors::PRINT,
        kConnectorPolicyValue);
#endif  // !BUILDFLAG(IS_ANDROID)
  }
#endif  // BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)

  SignalsAggregationResponse CollectSignals(
      Trigger trigger = Trigger::kBrowserNavigation) {
    SignalsAggregationRequest request;
    request.trigger = trigger;
    SignalsAggregationResponse response;
    base::test::TestFuture<void> done_future;
    collector_->GetSignal(SignalName::kBrowserContextSignals,
                          UserPermission::kGranted, request, response,
                          done_future.GetCallback());
    EXPECT_TRUE(done_future.Wait());
    return response;
  }

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_ANDROID)
  base::test::ScopedFeatureList scoped_feature_list_;
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_ANDROID)
#if BUILDFLAG(IS_WIN)
  test::ScopedAppBoundEncryptionOverrides app_bound_overrides_;
#endif  // BUILDFLAG(IS_WIN)
  content::BrowserTaskEnvironment task_environment_;
  base::HistogramTester histogram_tester_;
  std::unique_ptr<TestingProfile> profile_;
  std::unique_ptr<ProfileSignalsCollector> collector_;
};

TEST_F(ProfileSignalsCollectorUnitTest, CollectSignals_BasicFields) {
  TestingBrowserProcess::GetGlobal()->local_state()->SetBoolean(
      prefs::kBuiltInDnsClientEnabled, true);
  profile_->GetPrefs()->SetBoolean(prefs::kSafeBrowsingEnabled, true);
  profile_->GetPrefs()->SetBoolean(prefs::kSafeBrowsingEnhanced, false);

  SignalsAggregationResponse response = CollectSignals();
  ASSERT_FALSE(response.top_level_error.has_value());
  ASSERT_TRUE(response.profile_signals_response.has_value());

  const ProfileSignalsResponse& profile_signals =
      response.profile_signals_response.value();
  EXPECT_TRUE(profile_signals.built_in_dns_client_enabled);
  EXPECT_EQ(profile_signals.safe_browsing_protection_level,
            safe_browsing::SafeBrowsingState::STANDARD_PROTECTION);
  EXPECT_EQ(profile_signals.profile_id, kFakeProfileId);
  EXPECT_FALSE(profile_signals.app_bound_encryption_state.has_value());

  histogram_tester_.ExpectUniqueSample(kCollectionSuccessHistogram,
                                       SignalName::kBrowserContextSignals, 1);
  histogram_tester_.ExpectTotalCount(
      kBrowserContextSignalsSuccessLatencyHistogram, 1);
  histogram_tester_.ExpectTotalCount(kCollectionFailureHistogram, 0);
}

#if BUILDFLAG(IS_WIN)
class ProfileSignalsCollectorAppBoundDisabledTest
    : public ProfileSignalsCollectorUnitTest {
 protected:
  ProfileSignalsCollectorAppBoundDisabledTest()
      : ProfileSignalsCollectorUnitTest(/*enable_device_trust_signal=*/false) {}
};

TEST_F(ProfileSignalsCollectorAppBoundDisabledTest,
       AppBoundEncryptionState_FeatureDisabled) {
  TestingBrowserProcess::GetGlobal()
      ->set_additional_os_crypt_async_provider_for_test(
          /*precedence=*/10u,
          std::make_unique<test::FakeAppBoundKeyProvider>(
              std::string(os_crypt_async::kAppBoundDataPrefix)));

  SignalsAggregationResponse response = CollectSignals();
  ASSERT_TRUE(response.profile_signals_response.has_value());
  EXPECT_FALSE(response.profile_signals_response->app_bound_encryption_state
                   .has_value());
}

class ProfileSignalsCollectorAppBoundEnabledTest
    : public ProfileSignalsCollectorUnitTest {
 protected:
  ProfileSignalsCollectorAppBoundEnabledTest()
      : ProfileSignalsCollectorUnitTest(/*enable_device_trust_signal=*/true) {}
};

TEST_F(ProfileSignalsCollectorAppBoundEnabledTest,
       AppBoundEncryptionState_NonNavigationTriggerIgnored) {
  TestingBrowserProcess::GetGlobal()
      ->set_additional_os_crypt_async_provider_for_test(
          /*precedence=*/10u,
          std::make_unique<test::FakeAppBoundKeyProvider>(
              std::string(os_crypt_async::kAppBoundDataPrefix)));

  for (Trigger trigger : {Trigger::kUnspecified, Trigger::kSignalsReport}) {
    SCOPED_TRACE(static_cast<int>(trigger));
    SignalsAggregationResponse response = CollectSignals(trigger);
    ASSERT_TRUE(response.profile_signals_response.has_value());
    EXPECT_FALSE(response.profile_signals_response->app_bound_encryption_state
                     .has_value());
  }
}

TEST_F(ProfileSignalsCollectorAppBoundEnabledTest,
       AppBoundEncryptionState_Enabled) {
  TestingBrowserProcess::GetGlobal()
      ->set_additional_os_crypt_async_provider_for_test(
          /*precedence=*/10u,
          std::make_unique<test::FakeAppBoundKeyProvider>(
              std::string(os_crypt_async::kAppBoundDataPrefix)));

  SignalsAggregationResponse response = CollectSignals();
  ASSERT_TRUE(response.profile_signals_response.has_value());
  EXPECT_EQ(response.profile_signals_response->app_bound_encryption_state,
            AppBoundEncryptionState::kEnabled);

  histogram_tester_.ExpectUniqueSample(kCollectionSuccessHistogram,
                                       SignalName::kBrowserContextSignals, 1);
  histogram_tester_.ExpectTotalCount(
      kBrowserContextSignalsSuccessLatencyHistogram, 1);
}

TEST_F(ProfileSignalsCollectorAppBoundEnabledTest,
       AppBoundEncryptionState_DisabledByPolicy) {
  app_bound_overrides_.set_support_level(
      os_crypt::SupportLevel::kDisabledByPolicy);
  TestingBrowserProcess::GetGlobal()
      ->set_additional_os_crypt_async_provider_for_test(
          /*precedence=*/10u,
          std::make_unique<test::FakeAppBoundKeyProvider>("v10"));

  SignalsAggregationResponse response = CollectSignals();
  ASSERT_TRUE(response.profile_signals_response.has_value());
  EXPECT_EQ(response.profile_signals_response->app_bound_encryption_state,
            AppBoundEncryptionState::kDisabledByPolicy);
}

TEST_F(ProfileSignalsCollectorAppBoundEnabledTest,
       AppBoundEncryptionState_DeferredOSCryptAsyncCallback) {
  base::test::TestFuture<os_crypt_async::KeyProvider::KeyCallback>
      key_callback_future;
  TestingBrowserProcess::GetGlobal()
      ->set_additional_os_crypt_async_provider_for_test(
          /*precedence=*/10u,
          std::make_unique<test::DeferredFakeAppBoundKeyProvider>(
              /*use_for_encryption=*/true, key_callback_future.GetCallback()));

  SignalsAggregationRequest request;
  request.trigger = Trigger::kBrowserNavigation;
  SignalsAggregationResponse response;
  base::test::TestFuture<void> done_future;
  collector_->GetSignal(SignalName::kBrowserContextSignals,
                        UserPermission::kGranted, request, response,
                        done_future.GetCallback());
  EXPECT_FALSE(done_future.IsReady());
  ASSERT_TRUE(key_callback_future.Wait());

  key_callback_future.Take().Run(
      std::string(os_crypt_async::kAppBoundDataPrefix),
      test::CreateFakeAppBoundKey());

  EXPECT_TRUE(done_future.Wait());
  ASSERT_TRUE(response.profile_signals_response.has_value());
  EXPECT_EQ(response.profile_signals_response->app_bound_encryption_state,
            AppBoundEncryptionState::kEnabled);

  histogram_tester_.ExpectUniqueSample(kCollectionSuccessHistogram,
                                       SignalName::kBrowserContextSignals, 1);
  histogram_tester_.ExpectTotalCount(
      kBrowserContextSignalsSuccessLatencyHistogram, 1);
}

TEST_F(ProfileSignalsCollectorAppBoundEnabledTest,
       AppBoundEncryptionState_CollectorDestroyedBeforeCallbackCompletes) {
  base::test::TestFuture<os_crypt_async::KeyProvider::KeyCallback>
      key_callback_future;
  TestingBrowserProcess::GetGlobal()
      ->set_additional_os_crypt_async_provider_for_test(
          /*precedence=*/10u,
          std::make_unique<test::DeferredFakeAppBoundKeyProvider>(
              /*use_for_encryption=*/true, key_callback_future.GetCallback()));

  SignalsAggregationRequest request;
  request.trigger = Trigger::kBrowserNavigation;
  std::optional<SignalsAggregationResponse> response{std::in_place};
  base::test::TestFuture<void> done_future;
  collector_->GetSignal(SignalName::kBrowserContextSignals,
                        UserPermission::kGranted, request, *response,
                        done_future.GetCallback());
  ASSERT_TRUE(key_callback_future.Wait());

  collector_.reset();
  response.reset();

  key_callback_future.Take().Run(
      std::string(os_crypt_async::kAppBoundDataPrefix),
      test::CreateFakeAppBoundKey());

  EXPECT_FALSE(done_future.IsReady());
  histogram_tester_.ExpectTotalCount(kCollectionSuccessHistogram, 0);
}

TEST_F(ProfileSignalsCollectorAppBoundDisabledTest,
       AppBoundEncryptionState_SignalsReportDisabled) {
  TestingBrowserProcess::GetGlobal()
      ->set_additional_os_crypt_async_provider_for_test(
          /*precedence=*/10u,
          std::make_unique<test::FakeAppBoundKeyProvider>(
              std::string(os_crypt_async::kAppBoundDataPrefix)));

  SignalsAggregationResponse response = CollectSignals(Trigger::kSignalsReport);
  ASSERT_TRUE(response.profile_signals_response.has_value());
  EXPECT_FALSE(response.profile_signals_response->app_bound_encryption_state
                   .has_value());
}

class ProfileSignalsCollectorAppBoundReportingEnabledTest
    : public ProfileSignalsCollectorUnitTest {
 protected:
  ProfileSignalsCollectorAppBoundReportingEnabledTest()
      : ProfileSignalsCollectorUnitTest(/*enable_device_trust_signal=*/false,
                                        /*enable_reporting_signal=*/true) {}
};

TEST_F(ProfileSignalsCollectorAppBoundReportingEnabledTest,
       AppBoundEncryptionState_SignalsReportEnabledIndependentlyOfDtc) {
  TestingBrowserProcess::GetGlobal()
      ->set_additional_os_crypt_async_provider_for_test(
          /*precedence=*/10u,
          std::make_unique<test::FakeAppBoundKeyProvider>(
              std::string(os_crypt_async::kAppBoundDataPrefix)));

  SignalsAggregationResponse report_response =
      CollectSignals(Trigger::kSignalsReport);
  ASSERT_TRUE(report_response.profile_signals_response.has_value());
  EXPECT_EQ(
      report_response.profile_signals_response->app_bound_encryption_state,
      AppBoundEncryptionState::kEnabled);

  for (Trigger trigger : {Trigger::kUnspecified, Trigger::kBrowserNavigation}) {
    SCOPED_TRACE(static_cast<int>(trigger));
    SignalsAggregationResponse other_response = CollectSignals(trigger);
    ASSERT_TRUE(other_response.profile_signals_response.has_value());
    EXPECT_FALSE(other_response.profile_signals_response
                     ->app_bound_encryption_state.has_value());
  }
}
#endif  // BUILDFLAG(IS_WIN)

#if BUILDFLAG(IS_ANDROID)
class ProfileSignalsCollectorAndroidConnectorsTest
    : public ProfileSignalsCollectorUnitTest,
      public testing::WithParamInterface<std::tuple<bool, bool>> {
 protected:
  ProfileSignalsCollectorAndroidConnectorsTest()
      : ProfileSignalsCollectorUnitTest(
            /*enable_bulk_data_entry_android=*/std::get<0>(GetParam()),
            /*enable_file_attached_android=*/std::get<1>(GetParam())) {}
};

TEST_P(ProfileSignalsCollectorAndroidConnectorsTest,
       CollectSignals_AnalysisConnectorProviders) {
  policy::SetDMTokenForTesting(policy::DMToken::CreateValidToken("dm_token"));
  base::ScopedClosureRunner reset_dm_token(base::BindOnce(
      &policy::SetDMTokenForTesting, policy::DMToken::CreateEmptyToken()));
  SetAllAnalysisConnectorPolicies();

  SignalsAggregationResponse response = CollectSignals();
  ASSERT_FALSE(response.top_level_error.has_value());
  ASSERT_TRUE(response.profile_signals_response.has_value());

  const ProfileSignalsResponse& profile_signals =
      response.profile_signals_response.value();
  EXPECT_THAT(profile_signals.file_downloaded_providers,
              testing::ElementsAre("google"));
  if (std::get<0>(GetParam())) {
    EXPECT_THAT(profile_signals.bulk_data_entry_providers,
                testing::ElementsAre("google"));
  } else {
    EXPECT_THAT(profile_signals.bulk_data_entry_providers, testing::IsEmpty());
  }
  if (std::get<1>(GetParam())) {
    EXPECT_THAT(profile_signals.file_attached_providers,
                testing::ElementsAre("google"));
  } else {
    EXPECT_THAT(profile_signals.file_attached_providers, testing::IsEmpty());
  }
  EXPECT_THAT(profile_signals.print_providers, testing::IsEmpty());
}

INSTANTIATE_TEST_SUITE_P(All,
                         ProfileSignalsCollectorAndroidConnectorsTest,
                         testing::Combine(testing::Bool(), testing::Bool()));
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS)
TEST_F(ProfileSignalsCollectorUnitTest,
       CollectSignals_AnalysisConnectorProviders) {
  policy::SetDMTokenForTesting(policy::DMToken::CreateValidToken("dm_token"));
  base::ScopedClosureRunner reset_dm_token(base::BindOnce(
      &policy::SetDMTokenForTesting, policy::DMToken::CreateEmptyToken()));
  SetAllAnalysisConnectorPolicies();

  SignalsAggregationResponse response = CollectSignals();
  ASSERT_FALSE(response.top_level_error.has_value());
  ASSERT_TRUE(response.profile_signals_response.has_value());

  const ProfileSignalsResponse& profile_signals =
      response.profile_signals_response.value();
  EXPECT_THAT(profile_signals.file_downloaded_providers,
              testing::ElementsAre("google"));
  EXPECT_THAT(profile_signals.file_attached_providers,
              testing::ElementsAre("google"));
  EXPECT_THAT(profile_signals.bulk_data_entry_providers,
              testing::ElementsAre("google"));
  EXPECT_THAT(profile_signals.print_providers, testing::ElementsAre("google"));
}
#endif  // BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS)
namespace {

constexpr char kFakeUserEnrollmentDomain[] = "fake.domain.google.com";
constexpr char kFakeUserAffiliationId[] = "fake-user-affiliation-id";

}  // namespace

// Covers the signals that are derived from the profile's cloud policy data,
// which requires a cloud policy manager wired onto the profile.
class ProfileSignalsCollectorPolicyTest : public testing::Test {
 protected:
  explicit ProfileSignalsCollectorPolicyTest(
      bool enable_isolated_mode = false) {
    if (enable_isolated_mode) {
      scoped_feature_list_.InitAndEnableFeature(
          enterprise_isolated_mode::kEnterpriseIsolatedModeMilestone2);
    }
  }

  void SetUp() override {
    TestingProfile::Builder builder;
    builder.AddTestingFactory(
        enterprise::ProfileIdServiceFactory::GetInstance(),
        base::BindRepeating(&CreateProfileIdService));
#if !BUILDFLAG(IS_CHROMEOS)
    builder.SetUserCloudPolicyManager(BuildCloudPolicyManager());
#endif
    profile_ = builder.Build();
#if BUILDFLAG(IS_CHROMEOS)
    profile_->SetUserCloudPolicyManagerAsh(BuildCloudPolicyManagerAsh());
#endif

    // InitForTesting() does not connect the profile's policy store the way
    // production Init() does; user_affiliation_ids() reads through it.
    profile_->GetProfilePolicyConnector()->SetPolicyStoreForTesting(
        policy_store());

    collector_ = std::make_unique<ProfileSignalsCollector>(profile_.get());
  }

  void TearDown() override {
    collector_.reset();
    profile_.reset();
  }

  policy::CloudPolicyStore* policy_store() {
    return profile_->GetCloudPolicyManager()->core()->store();
  }

  void SetFakePolicyAndPrefData() {
    auto policy_data = std::make_unique<enterprise_management::PolicyData>();
    policy_data->set_managed_by(kFakeUserEnrollmentDomain);
    policy_data->add_user_affiliation_ids(kFakeUserAffiliationId);
    SetUserPolicyData(std::move(policy_data));

    TestingBrowserProcess::GetGlobal()->local_state()->SetBoolean(
        prefs::kBuiltInDnsClientEnabled, true);

    // Give the testing profile a safe browsing level of "STANDARD_PROTECTION"
    profile_->GetPrefs()->SetBoolean(prefs::kSafeBrowsingEnabled, true);
    profile_->GetPrefs()->SetBoolean(prefs::kSafeBrowsingEnhanced, false);
  }

  void SetUserPolicyData(
      std::unique_ptr<enterprise_management::PolicyData> policy_data) {
    policy_store()->set_policy_data_for_testing(std::move(policy_data));
  }

  // Helper function to check the profile level signals are collected correctly.
  void CheckSignalsCollected(ProfileSignalsResponse& response,
                             bool expected_is_isolated_mode = false) {
    EXPECT_EQ(response.profile_enrollment_domain, kFakeUserEnrollmentDomain);
    EXPECT_THAT(response.profile_affiliation_ids,
                testing::ElementsAre(kFakeUserAffiliationId));
    EXPECT_EQ(response.safe_browsing_protection_level,
              safe_browsing::SafeBrowsingState::STANDARD_PROTECTION);
    EXPECT_TRUE(response.built_in_dns_client_enabled);
    EXPECT_EQ(response.is_isolated_mode, expected_is_isolated_mode);
  }

  // Verifies that exactly one successful browser context signals collection
  // was recorded.
  void ExpectCollectionSuccessLogged() {
    histogram_tester_.ExpectUniqueSample(kCollectionSuccessHistogram,
                                         SignalName::kBrowserContextSignals, 1);
    histogram_tester_.ExpectTotalCount(
        kBrowserContextSignalsSuccessLatencyHistogram, 1);
    histogram_tester_.ExpectTotalCount(kCollectionFailureHistogram, 0);
  }

  // Verifies that no browser context signals collection outcome was recorded.
  void ExpectNoCollectionOutcomeLogged() {
    histogram_tester_.ExpectTotalCount(kCollectionSuccessHistogram, 0);
    histogram_tester_.ExpectTotalCount(
        kBrowserContextSignalsSuccessLatencyHistogram, 0);
    histogram_tester_.ExpectTotalCount(kCollectionFailureHistogram, 0);
  }

  SignalsAggregationResponse CollectSignals(
      BaseSignalsCollector& collector,
      UserPermission permission,
      SignalName signal_name = SignalName::kBrowserContextSignals) {
    SignalsAggregationRequest empty_request;
    SignalsAggregationResponse response;
    base::test::TestFuture<void> done_future;
    collector.GetSignal(signal_name, permission, empty_request, response,
                        done_future.GetCallback());
    EXPECT_TRUE(done_future.Wait());
    return response;
  }

  // Declared before `task_environment_` so feature state is set before
  // ThreadPool threads start; see base/test/scoped_feature_list.h.
  base::test::ScopedFeatureList scoped_feature_list_;
  content::BrowserTaskEnvironment task_environment_;
  base::HistogramTester histogram_tester_;
  std::unique_ptr<TestingProfile> profile_;
  std::unique_ptr<ProfileSignalsCollector> collector_;

 private:
#if BUILDFLAG(IS_CHROMEOS)
  std::unique_ptr<policy::UserCloudPolicyManagerAsh>
  BuildCloudPolicyManagerAsh() {
    auto store = std::make_unique<policy::MockCloudPolicyStore>(
        policy::dm_protocol::GetChromeUserPolicyType());
    EXPECT_CALL(*store, Load()).Times(testing::AnyNumber());

    auto external_data_manager =
        std::make_unique<policy::MockCloudExternalDataManager>();
    external_data_manager->SetPolicyStore(store.get());

    return std::make_unique<policy::UserCloudPolicyManagerAsh>(
        TestingBrowserProcess::GetGlobal()->local_state(),
        test_url_loader_factory_.GetSafeWeakWrapper(),
        TestingBrowserProcess::GetGlobal()
            ->platform_part()
            ->browser_policy_connector_ash(),
        profile_.get(), std::move(store),
        /*extension_install_store=*/nullptr, std::move(external_data_manager),
        base::FilePath(),
        policy::UserCloudPolicyManagerAsh::PolicyEnforcement::kPolicyRequired,
        /*policy_refresh_timeout=*/base::TimeDelta(),
        /*fatal_error_callback=*/base::OnceClosure(),
        AccountId::FromUserEmail("user@test.com"),
        task_environment_.GetMainThreadTaskRunner());
  }

  network::TestURLLoaderFactory test_url_loader_factory_;
#else
  std::unique_ptr<policy::UserCloudPolicyManager> BuildCloudPolicyManager() {
    auto store = std::make_unique<policy::MockUserCloudPolicyStore>(
        policy::dm_protocol::GetChromeUserPolicyType());
    EXPECT_CALL(*store, Load()).Times(testing::AnyNumber());

    return std::make_unique<policy::UserCloudPolicyManager>(
        std::move(store), /*extension_install_store=*/nullptr, base::FilePath(),
        /*cloud_external_data_manager=*/nullptr,
        base::SingleThreadTaskRunner::GetCurrentDefault(),
        network::TestNetworkConnectionTracker::CreateGetter());
  }
#endif  // BUILDFLAG(IS_CHROMEOS)
};

// Test that runs a sanity check on the set of signals supported by this
// collector. Will need to be updated if new signals become supported.
TEST_F(ProfileSignalsCollectorPolicyTest, SupportedBrowserContextSignalNames) {
  const base::EnumSet<SignalName> supported_signals{
      SignalName::kBrowserContextSignals};
  EXPECT_EQ(collector_->GetSupportedSignalNames(), supported_signals);
}

// Happy path test case for OS signals collection with full permission.
TEST_F(ProfileSignalsCollectorPolicyTest, GetSignal_Success) {
  SetFakePolicyAndPrefData();

  SignalsAggregationResponse response =
      CollectSignals(*collector_, UserPermission::kGranted);

  ASSERT_FALSE(response.top_level_error.has_value());
  ASSERT_TRUE(response.profile_signals_response);
  CheckSignalsCollected(response.profile_signals_response.value(),
                        /*expected_is_isolated_mode=*/false);
  ExpectCollectionSuccessLogged();
}

// Tests that signal collection, including the profile affiliation IDs, is still
// complete even when consent is missing.
TEST_F(ProfileSignalsCollectorPolicyTest, GetSignal_MissingConsent) {
  SetFakePolicyAndPrefData();

  SignalsAggregationResponse response =
      CollectSignals(*collector_, UserPermission::kMissingConsent);

  ASSERT_FALSE(response.top_level_error.has_value());
  ASSERT_TRUE(response.profile_signals_response);
  CheckSignalsCollected(response.profile_signals_response.value());
  ExpectCollectionSuccessLogged();
}

// Tests that the profile affiliation IDs are read from the user policy on every
// collection (including when no user policy is loaded), and that the device
// affiliation IDs are never reported in their place.
TEST_F(ProfileSignalsCollectorPolicyTest,
       GetSignal_ProfileAffiliationIdsReadOnEveryCollection) {
  TestingBrowserProcess::GetGlobal()
      ->browser_policy_connector()
      ->SetDeviceAffiliatedIdsForTesting({"device-id"});

  ASSERT_FALSE(policy_store()->has_policy());
  SignalsAggregationResponse unmanaged_response =
      CollectSignals(*collector_, UserPermission::kGranted);
  ASSERT_TRUE(unmanaged_response.profile_signals_response);
  EXPECT_FALSE(unmanaged_response.profile_signals_response
                   ->profile_enrollment_domain.has_value());
  EXPECT_THAT(
      unmanaged_response.profile_signals_response->profile_affiliation_ids,
      testing::IsEmpty());

  auto policy_data = std::make_unique<enterprise_management::PolicyData>();
  policy_data->add_user_affiliation_ids("id1");
  policy_data->add_user_affiliation_ids("id2");
  SetUserPolicyData(std::move(policy_data));
  SignalsAggregationResponse managed_response =
      CollectSignals(*collector_, UserPermission::kGranted);
  ASSERT_TRUE(managed_response.profile_signals_response);
  EXPECT_THAT(
      managed_response.profile_signals_response->profile_affiliation_ids,
      testing::ElementsAre("id1", "id2"));

  SetUserPolicyData(std::make_unique<enterprise_management::PolicyData>());
  SignalsAggregationResponse empty_policy_response =
      CollectSignals(*collector_, UserPermission::kGranted);
  ASSERT_TRUE(empty_policy_response.profile_signals_response);
  EXPECT_THAT(
      empty_policy_response.profile_signals_response->profile_affiliation_ids,
      testing::IsEmpty());

  SetUserPolicyData(nullptr);
  SignalsAggregationResponse cleared_response =
      CollectSignals(*collector_, UserPermission::kGranted);
  ASSERT_TRUE(cleared_response.profile_signals_response);
  EXPECT_FALSE(cleared_response.profile_signals_response
                   ->profile_enrollment_domain.has_value());
  EXPECT_THAT(
      cleared_response.profile_signals_response->profile_affiliation_ids,
      testing::IsEmpty());
}

// Tests that an unsupported signal is marked as unsupported.
TEST_F(ProfileSignalsCollectorPolicyTest, GetBrowserContextSignal_Unsupported) {
  SignalsAggregationResponse response = CollectSignals(
      *collector_, UserPermission::kGranted, SignalName::kAntiVirus);

  ASSERT_TRUE(response.top_level_error.has_value());
  EXPECT_EQ(response.top_level_error.value(),
            SignalCollectionError::kUnsupported);
  ExpectNoCollectionOutcomeLogged();
}

// Tests that signal collection is halted if permission is not sufficient.
TEST_F(ProfileSignalsCollectorPolicyTest, GetSignal_MissingUser) {
  SignalsAggregationResponse response =
      CollectSignals(*collector_, UserPermission::kMissingUser);

  ASSERT_FALSE(response.top_level_error.has_value());
  ASSERT_FALSE(response.profile_signals_response);
  ExpectNoCollectionOutcomeLogged();
}

class ProfileSignalsCollectorIsolatedModeTest
    : public ProfileSignalsCollectorPolicyTest {
 protected:
  ProfileSignalsCollectorIsolatedModeTest()
      : ProfileSignalsCollectorPolicyTest(/*enable_isolated_mode=*/true) {}

 private:
  enterprise_isolated_mode::ScopedIsolatedModeOverrideForTesting
      scoped_isolated_mode_;
};

TEST_F(ProfileSignalsCollectorIsolatedModeTest, GetSignal_IsolatedModeProfile) {
  SetFakePolicyAndPrefData();
  Profile* isolated_profile =
      profile_->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  ASSERT_TRUE(isolated_profile->IsEnterpriseIsolatedModeProfile());

  ProfileSignalsCollector signals_collector(isolated_profile);
  SignalsAggregationResponse response =
      CollectSignals(signals_collector, UserPermission::kGranted);

  ASSERT_FALSE(response.top_level_error.has_value());
  ASSERT_TRUE(response.profile_signals_response);
  CheckSignalsCollected(response.profile_signals_response.value(),
                        /*expected_is_isolated_mode=*/true);
  ExpectCollectionSuccessLogged();
}

}  // namespace device_signals
