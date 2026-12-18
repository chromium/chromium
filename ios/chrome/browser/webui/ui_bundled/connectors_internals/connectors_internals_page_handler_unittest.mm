// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/webui/ui_bundled/connectors_internals/connectors_internals_page_handler.h"

#import <memory>
#import <string>
#import <utility>
#import <vector>

#import "base/functional/bind.h"
#import "base/memory/raw_ptr.h"
#import "base/scoped_observation.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/test_future.h"
#import "base/time/time.h"
#import "base/values.h"
#import "components/device_signals/core/browser/pref_names.h"
#import "components/enterprise/browser/controller/chrome_browser_cloud_management_controller.h"
#import "components/enterprise/browser/controller/fake_browser_dm_token_storage.h"
#import "components/enterprise/browser/reporting/common_pref_names.h"
#import "components/enterprise/browser/reporting/reporting_delegate_factory.h"
#import "components/enterprise/browser/reporting/reporting_features.h"
#import "components/enterprise/browser/reporting/saas_usage/saas_usage_reporting_delegate_factory.h"
#import "components/enterprise/client_certificates/core/certificate_provisioning_service.h"
#import "components/enterprise/client_certificates/core/features.h"
#import "components/enterprise/client_certificates/ios/certificate_provisioning_service_ios.h"
#import "components/enterprise/client_certificates/ios/mock_certificate_provisioning_service_ios.h"
#import "components/enterprise/connectors/connectors_internals.mojom.h"
#import "components/enterprise/connectors/core/connectors_internals_utils.h"
#import "components/enterprise/device_trust/core/attestation/attestation_service.h"
#import "components/enterprise/device_trust/core/common_types.h"
#import "components/enterprise/device_trust/core/device_trust_connector_service.h"
#import "components/enterprise/device_trust/core/device_trust_service.h"
#import "components/enterprise/device_trust/core/signals/signals_service.h"
#import "components/enterprise/net/core/enterprise_proxy_service.h"
#import "components/enterprise/net/core/features.h"
#import "components/enterprise/net/core/prefs.h"
#import "components/policy/core/common/management/management_service.h"
#import "components/prefs/pref_service.h"
#import "ios/chrome/browser/enterprise/connectors/device_trust/features.h"
#import "ios/chrome/browser/enterprise/connectors/device_trust/model/device_trust_connector_service_factory_ios.h"
#import "ios/chrome/browser/enterprise/connectors/device_trust/model/device_trust_service_factory_ios.h"
#import "ios/chrome/browser/enterprise/proxy/model/enterprise_network_auth_service_factory_ios.h"
#import "ios/chrome/browser/enterprise/proxy/model/enterprise_proxy_service_factory_ios.h"
#import "ios/chrome/browser/enterprise/signals/model/ios_user_permission_service_factory.h"
#import "ios/chrome/browser/policy/model/browser_management_service.h"
#import "ios/chrome/browser/policy/model/browser_management_service_factory.h"
#import "ios/chrome/browser/policy/model/browser_policy_connector_ios.h"
#import "ios/chrome/browser/policy/model/reporting/cloud_profile_reporting_service_factory_ios.h"
#import "ios/chrome/browser/policy/model/reporting/cloud_profile_reporting_service_ios.h"
#import "ios/chrome/browser/policy/model/reporting/features.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/testing_factories.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/chrome/test/testing_application_context.h"
#import "ios/web/public/test/web_task_environment.h"
#import "mojo/public/cpp/bindings/remote.h"
#import "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#import "services/network/test/test_url_loader_factory.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

namespace {

base::DictValue CreatePvdPolicy(std::string_view pvd_id) {
  base::DictValue policy;
  policy.Set("pvd_id", pvd_id);
  return policy;
}

// Observer that waits for `EnterpriseProxyService` refresh transitions using
// `base::test::TestFuture`.
class TestEnterpriseProxyServiceObserver
    : public enterprise_net::EnterpriseProxyService::Observer {
 public:
  explicit TestEnterpriseProxyServiceObserver(
      enterprise_net::EnterpriseProxyService* proxy_service)
      : proxy_service_(proxy_service) {
    observation_.Observe(proxy_service_);
  }
  ~TestEnterpriseProxyServiceObserver() override = default;

  // Waits until `proxy_service_` starts a refresh.
  bool WaitForRefreshStarted() { return refresh_started_future_.Wait(); }

  // Waits until `proxy_service_` finishes refreshing.
  bool WaitForRefreshCompleted() { return refresh_completed_future_.Wait(); }

  // Resets the futures to observe a subsequent refresh cycle.
  void Reset() {
    refresh_started_future_.Clear();
    refresh_completed_future_.Clear();
  }

  // enterprise_net::EnterpriseProxyService::Observer:
  void OnDynamicProxyConfigsStatusChanged() override {
    if (proxy_service_->IsRefreshInProgress()) {
      if (!refresh_started_future_.IsReady()) {
        refresh_started_future_.SetValue();
      }
    } else {
      if (!refresh_completed_future_.IsReady()) {
        refresh_completed_future_.SetValue();
      }
    }
  }

  void OnEnterpriseProxyServiceDestroyed() override { observation_.Reset(); }

 private:
  raw_ptr<enterprise_net::EnterpriseProxyService> proxy_service_ = nullptr;
  base::ScopedObservation<enterprise_net::EnterpriseProxyService,
                          enterprise_net::EnterpriseProxyService::Observer>
      observation_{this};
  base::test::TestFuture<void> refresh_started_future_;
  base::test::TestFuture<void> refresh_completed_future_;
};

class FakeAttestationService
    : public enterprise_connectors::AttestationService {
 public:
  FakeAttestationService() = default;
  ~FakeAttestationService() override = default;

  void BuildChallengeResponseForVAChallenge(
      const std::string& challenge,
      base::DictValue signals,
      enterprise_connectors::DTCPolicyLevelSet levels,
      AttestationCallback callback) override {}
};

class FakeSignalsService : public enterprise_connectors::SignalsService {
 public:
  explicit FakeSignalsService(base::DictValue signals)
      : signals_(std::move(signals)) {}
  ~FakeSignalsService() override = default;

  void CollectSignals(CollectSignalsCallback callback) override {
    std::move(callback).Run(signals_.Clone());
  }

 private:
  base::DictValue signals_;
};

class FakeDeviceTrustService
    : public enterprise_connectors::DeviceTrustService {
 public:
  FakeDeviceTrustService(
      bool is_enabled,
      base::DictValue signals,
      enterprise_connectors::DeviceTrustConnectorService* connector_service)
      : enterprise_connectors::DeviceTrustService(
            std::make_unique<FakeAttestationService>(),
            std::make_unique<FakeSignalsService>(std::move(signals)),
            connector_service),
        is_enabled_(is_enabled) {}
  ~FakeDeviceTrustService() override = default;

  bool IsEnabled() const override { return is_enabled_; }

 private:
  bool is_enabled_;
};

std::unique_ptr<client_certificates::CertificateProvisioningServiceIOS>
CreateEnabledBrowserCertificateProvisioningService() {
  auto service = std::make_unique<testing::NiceMock<
      client_certificates::MockCertificateProvisioningServiceIOS>>();
  client_certificates::CertificateProvisioningService::Status status(
      /*is_provisioning=*/false);
  status.is_policy_enabled = true;
  ON_CALL(*service, GetCurrentStatus()).WillByDefault(testing::Return(status));
  return service;
}

class ConnectorsInternalsPageHandlerTest : public PlatformTest {
 public:
  void SetUp() override {
    PlatformTest::SetUp();
    scoped_feature_list_.InitAndEnableFeature(
        enterprise_net::kEnableDynamicRouteFetching);
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        EnterpriseNetworkAuthServiceFactoryIOS::GetInstance(),
        EnterpriseNetworkAuthServiceFactoryIOS::GetDefaultFactory());
    builder.AddTestingFactory(
        EnterpriseProxyServiceFactoryIOS::GetInstance(),
        EnterpriseProxyServiceFactoryIOS::GetDefaultFactory());
    builder.SetSharedURLLoaderFactory(
        test_url_loader_factory_.GetSafeWeakWrapper());
    profile_ = std::move(builder).Build();
    handler_ = std::make_unique<ConnectorsInternalsPageHandler>(
        page_handler_.BindNewPipeAndPassReceiver(), profile_.get());
  }

  void TearDown() override {
    handler_.reset();
    page_handler_.reset();
    profile_.reset();
    TestingApplicationContext::GetGlobal()
        ->GetBrowserPolicyConnector()
        ->Shutdown();
    PlatformTest::TearDown();
  }

 protected:
  void SetManagementAuthority(ProfileIOS* profile,
                              policy::EnterpriseManagementAuthority authority) {
    policy::BrowserManagementService* management_service =
        policy::BrowserManagementServiceFactory::GetForProfile(profile);
    ASSERT_TRUE(management_service);
    management_service->SetManagementAuthoritiesForTesting(authority);
  }

  std::unique_ptr<TestProfileIOS> BuildProfileWithFakeDeviceTrustService() {
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        DeviceTrustServiceFactoryIOS::GetInstance(),
        base::BindOnce(
            [](ProfileIOS& profile) {
              base::DictValue signals;
              signals.Set("test_signal_key", "test_signal_value");
              return std::make_unique<FakeDeviceTrustService>(
                  /*is_enabled=*/true, std::move(signals),
                  DeviceTrustConnectorServiceFactoryIOS::GetForProfile(
                      profile));
            }));
    return std::move(builder).Build();
  }

  base::test::ScopedFeatureList scoped_feature_list_;
  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  policy::FakeBrowserDMTokenStorage fake_dm_token_storage_;
  network::TestURLLoaderFactory test_url_loader_factory_;
  std::unique_ptr<TestProfileIOS> profile_;
  mojo::Remote<connectors_internals::mojom::PageHandler> page_handler_;
  std::unique_ptr<ConnectorsInternalsPageHandler> handler_;
};

// Tests that GetSignalsReportingState returns an error when the profile is
// null.
TEST_F(ConnectorsInternalsPageHandlerTest,
       GetSignalsReportingState_NullProfile) {
  mojo::Remote<connectors_internals::mojom::PageHandler>
      null_profile_page_handler;
  ConnectorsInternalsPageHandler null_profile_handler(
      null_profile_page_handler.BindNewPipeAndPassReceiver(), nullptr);

  base::test::TestFuture<connectors_internals::mojom::SignalsReportingStatePtr>
      future;
  null_profile_page_handler->GetSignalsReportingState(future.GetCallback());
  auto state = future.Take();

  ASSERT_TRUE(state);
  EXPECT_EQ(state->error_info, "Profile unavailable");
  EXPECT_FALSE(state->status_report_enabled);
  EXPECT_FALSE(state->signals_report_enabled);
  EXPECT_FALSE(state->can_collect_all_fields);
}

// Tests that GetSignalsReportingState returns an error and disabled status
// reporting when the kIOSSignalSharingEnabled feature is disabled.
TEST_F(ConnectorsInternalsPageHandlerTest,
       GetSignalsReportingState_FeatureDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      enterprise_reporting::kIOSSignalSharingEnabled);

  base::test::TestFuture<connectors_internals::mojom::SignalsReportingStatePtr>
      future;
  page_handler_->GetSignalsReportingState(future.GetCallback());
  auto state = future.Take();

  ASSERT_TRUE(state);
  EXPECT_EQ(state->error_info,
            "User signals reporting is unsupported on the current platform");
  EXPECT_FALSE(state->status_report_enabled);
  EXPECT_FALSE(state->signals_report_enabled);
}

// Tests that GetSignalsReportingState handles the default profile environment
// where reporting services are not initialized, returning an appropriate error.
TEST_F(ConnectorsInternalsPageHandlerTest,
       GetSignalsReportingState_FeatureEnabled_ReportingServiceUnavailable) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      enterprise_reporting::kIOSSignalSharingEnabled);

  base::test::TestFuture<connectors_internals::mojom::SignalsReportingStatePtr>
      future;
  page_handler_->GetSignalsReportingState(future.GetCallback());
  auto state = future.Take();

  ASSERT_TRUE(state);
  EXPECT_EQ(state->error_info, "Profile reporting service unavailable");
  EXPECT_FALSE(state->status_report_enabled);
  EXPECT_FALSE(state->signals_report_enabled);
  EXPECT_FALSE(state->can_collect_all_fields);
}

// Tests that GetSignalsReportingState returns an error when the reporting
// service is available but its report scheduler is unavailable.
TEST_F(ConnectorsInternalsPageHandlerTest,
       GetSignalsReportingState_FeatureEnabled_ReportSchedulerUnavailable) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/{enterprise_reporting::kIOSSignalSharingEnabled},
      /*disabled_features=*/{enterprise_reporting::kCloudProfileReporting});

  TestProfileIOS::Builder builder;
  builder.AddTestingFactory(
      enterprise_reporting::CloudProfileReportingServiceFactoryIOS::
          GetInstance(),
      base::BindOnce([](ProfileIOS& profile) {
        return std::make_unique<
            enterprise_reporting::CloudProfileReportingServiceIOS>(
            /*profile_id_service=*/nullptr,
            /*url_loader_factory=*/nullptr,
            /*profile_name=*/"",
            /*reporting_delegate_factory=*/nullptr,
            /*signals_aggregator=*/nullptr,
            /*saas_usage_reporting_delegate_factory=*/nullptr,
            /*pref_service=*/nullptr);
      }));
  std::unique_ptr<TestProfileIOS> test_profile = std::move(builder).Build();

  mojo::Remote<connectors_internals::mojom::PageHandler> test_page_handler;
  ConnectorsInternalsPageHandler test_handler(
      test_page_handler.BindNewPipeAndPassReceiver(), test_profile.get());

  base::test::TestFuture<connectors_internals::mojom::SignalsReportingStatePtr>
      future;
  test_page_handler->GetSignalsReportingState(future.GetCallback());
  auto state = future.Take();

  ASSERT_TRUE(state);
  EXPECT_EQ(state->error_info, "Profile report scheduler unavailable");
  EXPECT_FALSE(state->status_report_enabled);
  EXPECT_FALSE(state->signals_report_enabled);
  EXPECT_FALSE(state->can_collect_all_fields);
}

// Tests that GetSignalsReportingState correctly retrieves and formats upload
// timestamps and configuration from preferences.
TEST_F(ConnectorsInternalsPageHandlerTest,
       GetSignalsReportingState_FeatureEnabled_WithTimestamps) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      enterprise_reporting::kIOSSignalSharingEnabled);

  base::Time attempt_time = base::Time::Now() - base::Hours(2);
  base::Time success_time = base::Time::Now() - base::Hours(1);
  profile_->GetPrefs()->SetTime(
      enterprise_reporting::kLastSignalsUploadAttemptTimestamp, attempt_time);
  profile_->GetPrefs()->SetTime(
      enterprise_reporting::kLastSignalsUploadSucceededTimestamp, success_time);
  profile_->GetPrefs()->SetString(
      enterprise_reporting::kLastSignalsUploadSucceededConfig, "test_config");

  base::test::TestFuture<connectors_internals::mojom::SignalsReportingStatePtr>
      future;
  page_handler_->GetSignalsReportingState(future.GetCallback());
  auto state = future.Take();

  ASSERT_TRUE(state);
  EXPECT_FALSE(state->last_upload_attempt_timestamp.empty());
  EXPECT_FALSE(state->last_upload_success_timestamp.empty());
  EXPECT_EQ(state->last_signals_upload_config, "test_config");
  EXPECT_FALSE(state->can_collect_all_fields);
}

// Tests that GetDeviceTrustState returns unsupported state when the
// kEnableIOSDeviceTrustConnector feature is disabled.
TEST_F(ConnectorsInternalsPageHandlerTest,
       GetDeviceTrustState_FeatureDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      enterprise_connectors::features::kEnableIOSDeviceTrustConnector);

  base::test::TestFuture<connectors_internals::mojom::DeviceTrustStatePtr>
      future;
  page_handler_->GetDeviceTrustState(future.GetCallback());
  auto state = future.Take();

  ASSERT_TRUE(state);
  EXPECT_FALSE(state->is_enabled);
  ASSERT_TRUE(state->key_info);
  EXPECT_EQ(
      state->key_info->is_key_manager_initialized,
      connectors_internals::mojom::KeyManagerInitializedValue::UNSUPPORTED);
  EXPECT_TRUE(state->signals_json.empty());
  EXPECT_TRUE(state->policy_enabled_levels.empty());
  EXPECT_FALSE(state->consent_metadata);
}

// Tests that GetDeviceTrustState returns unsupported state for a managed
// profile without a DeviceTrustService (no testing factory, so the factory
// returns null because of `kNoServiceForTests`).
TEST_F(ConnectorsInternalsPageHandlerTest,
       GetDeviceTrustState_FeatureEnabled_NoDeviceTrustService) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      enterprise_connectors::features::kEnableIOSDeviceTrustConnector);
  SetManagementAuthority(profile_.get(),
                         policy::EnterpriseManagementAuthority::CLOUD_DOMAIN);
  ASSERT_FALSE(DeviceTrustServiceFactoryIOS::GetForProfile(profile_.get()));
  base::test::TestFuture<connectors_internals::mojom::DeviceTrustStatePtr>
      future;
  page_handler_->GetDeviceTrustState(future.GetCallback());
  auto state = future.Take();
  ASSERT_TRUE(state);
  EXPECT_FALSE(state->is_enabled);
  ASSERT_TRUE(state->key_info);
  EXPECT_EQ(
      state->key_info->is_key_manager_initialized,
      connectors_internals::mojom::KeyManagerInitializedValue::UNSUPPORTED);
  EXPECT_FALSE(state->consent_metadata);
}

// Tests that GetDeviceTrustState returns unsupported state for an unmanaged
// profile, even though a DeviceTrustService exists for it.
TEST_F(ConnectorsInternalsPageHandlerTest,
       GetDeviceTrustState_FeatureEnabled_UnmanagedProfile) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      enterprise_connectors::features::kEnableIOSDeviceTrustConnector);
  std::unique_ptr<TestProfileIOS> test_profile =
      BuildProfileWithFakeDeviceTrustService();
  SetManagementAuthority(test_profile.get(),
                         policy::EnterpriseManagementAuthority::NONE);
  ASSERT_TRUE(DeviceTrustServiceFactoryIOS::GetForProfile(test_profile.get()));
  mojo::Remote<connectors_internals::mojom::PageHandler> test_page_handler;
  ConnectorsInternalsPageHandler test_handler(
      test_page_handler.BindNewPipeAndPassReceiver(), test_profile.get());
  base::test::TestFuture<connectors_internals::mojom::DeviceTrustStatePtr>
      future;
  test_page_handler->GetDeviceTrustState(future.GetCallback());
  auto state = future.Take();
  ASSERT_TRUE(state);
  EXPECT_FALSE(state->is_enabled);
  ASSERT_TRUE(state->key_info);
  EXPECT_EQ(
      state->key_info->is_key_manager_initialized,
      connectors_internals::mojom::KeyManagerInitializedValue::UNSUPPORTED);
  EXPECT_TRUE(state->signals_json.empty());
  EXPECT_FALSE(state->consent_metadata);
}

// Tests that GetDeviceTrustState returns device trust details, formatted
// signals, and consent metadata when DeviceTrustService is available on a
// cloud-managed device.
TEST_F(ConnectorsInternalsPageHandlerTest,
       GetDeviceTrustState_FeatureEnabled_WithDeviceTrustService) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      enterprise_connectors::features::kEnableIOSDeviceTrustConnector);

  std::unique_ptr<TestProfileIOS> test_profile =
      BuildProfileWithFakeDeviceTrustService();
  SetManagementAuthority(test_profile.get(),
                         policy::EnterpriseManagementAuthority::CLOUD_DOMAIN);

  mojo::Remote<connectors_internals::mojom::PageHandler> test_page_handler;
  ConnectorsInternalsPageHandler test_handler(
      test_page_handler.BindNewPipeAndPassReceiver(), test_profile.get());

  base::test::TestFuture<connectors_internals::mojom::DeviceTrustStatePtr>
      future;
  test_page_handler->GetDeviceTrustState(future.GetCallback());
  auto state = future.Take();

  ASSERT_TRUE(state);
  EXPECT_TRUE(state->is_enabled);
  ASSERT_TRUE(state->key_info);
  EXPECT_EQ(state->key_info->is_key_manager_initialized,
            connectors_internals::mojom::KeyManagerInitializedValue::NO_KEY);
  EXPECT_NE(
      state->signals_json.find("\"test_signal_key\": \"test_signal_value\""),
      std::string::npos);
  ASSERT_TRUE(state->consent_metadata);
  EXPECT_TRUE(state->consent_metadata->can_collect_signals);
  EXPECT_FALSE(state->consent_metadata->consent_received);
}

// Tests that GetDeviceTrustState reports `can_collect_signals` and
// `consent_received` as false on an unmanaged device when user consent has not
// been given.
TEST_F(ConnectorsInternalsPageHandlerTest,
       GetDeviceTrustState_ConsentMetadata_MissingConsent) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      enterprise_connectors::features::kEnableIOSDeviceTrustConnector);

  std::unique_ptr<TestProfileIOS> test_profile =
      BuildProfileWithFakeDeviceTrustService();
  SetManagementAuthority(test_profile.get(),
                         policy::EnterpriseManagementAuthority::CLOUD);

  mojo::Remote<connectors_internals::mojom::PageHandler> test_page_handler;
  ConnectorsInternalsPageHandler test_handler(
      test_page_handler.BindNewPipeAndPassReceiver(), test_profile.get());

  base::test::TestFuture<connectors_internals::mojom::DeviceTrustStatePtr>
      future;
  test_page_handler->GetDeviceTrustState(future.GetCallback());
  auto state = future.Take();

  ASSERT_TRUE(state);
  ASSERT_TRUE(state->consent_metadata);
  EXPECT_FALSE(state->consent_metadata->can_collect_signals);
  EXPECT_FALSE(state->consent_metadata->consent_received);
}

// Tests that GetDeviceTrustState reports `can_collect_signals` and
// `consent_received` as true when user consent has been recorded.
TEST_F(ConnectorsInternalsPageHandlerTest,
       GetDeviceTrustState_ConsentMetadata_ConsentReceived) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      enterprise_connectors::features::kEnableIOSDeviceTrustConnector);

  std::unique_ptr<TestProfileIOS> test_profile =
      BuildProfileWithFakeDeviceTrustService();
  SetManagementAuthority(test_profile.get(),
                         policy::EnterpriseManagementAuthority::CLOUD);
  test_profile->GetPrefs()->SetBoolean(
      device_signals::prefs::kDeviceSignalsPermanentConsentReceived, true);

  mojo::Remote<connectors_internals::mojom::PageHandler> test_page_handler;
  ConnectorsInternalsPageHandler test_handler(
      test_page_handler.BindNewPipeAndPassReceiver(), test_profile.get());

  base::test::TestFuture<connectors_internals::mojom::DeviceTrustStatePtr>
      future;
  test_page_handler->GetDeviceTrustState(future.GetCallback());
  auto state = future.Take();

  ASSERT_TRUE(state);
  ASSERT_TRUE(state->consent_metadata);
  EXPECT_TRUE(state->consent_metadata->can_collect_signals);
  EXPECT_TRUE(state->consent_metadata->consent_received);
}

// Tests that GetDeviceTrustState sets `consent_metadata` to null when
// `UserPermissionService` is unavailable.
TEST_F(ConnectorsInternalsPageHandlerTest,
       GetDeviceTrustState_ConsentMetadata_NullUserPermissionService) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      enterprise_connectors::features::kEnableIOSDeviceTrustConnector);

  TestProfileIOS::Builder builder;
  builder.AddTestingFactory(
      DeviceTrustServiceFactoryIOS::GetInstance(),
      base::BindOnce([](ProfileIOS& profile) {
        base::DictValue signals;
        signals.Set("test_signal_key", "test_signal_value");
        return std::make_unique<FakeDeviceTrustService>(
            /*is_enabled=*/true, std::move(signals),
            DeviceTrustConnectorServiceFactoryIOS::GetForProfile(profile));
      }));
  builder.AddTestingFactory(IOSUserPermissionServiceFactory::GetInstance(),
                            KeyedServiceTestingFactoryIOS{});
  std::unique_ptr<TestProfileIOS> test_profile = std::move(builder).Build();
  SetManagementAuthority(test_profile.get(),
                         policy::EnterpriseManagementAuthority::CLOUD_DOMAIN);

  mojo::Remote<connectors_internals::mojom::PageHandler> test_page_handler;
  ConnectorsInternalsPageHandler test_handler(
      test_page_handler.BindNewPipeAndPassReceiver(), test_profile.get());

  base::test::TestFuture<connectors_internals::mojom::DeviceTrustStatePtr>
      future;
  test_page_handler->GetDeviceTrustState(future.GetCallback());
  auto state = future.Take();

  ASSERT_TRUE(state);
  EXPECT_TRUE(state->is_enabled);
  EXPECT_FALSE(state->consent_metadata);
}

// Tests that DeleteDeviceTrustKey runs its completion callback.
TEST_F(ConnectorsInternalsPageHandlerTest, DeleteDeviceTrustKey) {
  base::test::TestFuture<void> future;
  page_handler_->DeleteDeviceTrustKey(future.GetCallback());
  EXPECT_TRUE(future.Wait());
}

// Tests that `GetClientCertificateState()` exposes browser-level client
// certificate state for a regular profile.
TEST_F(ConnectorsInternalsPageHandlerTest,
       GetClientCertificateState_WithProfile) {
  TestingApplicationContext::GetGlobal()
      ->GetBrowserPolicyConnector()
      ->chrome_browser_cloud_management_controller()
      ->SetCertificateProvisioningServiceForTesting(
          CreateEnabledBrowserCertificateProvisioningService());

  base::test::TestFuture<connectors_internals::mojom::ClientCertificateStatePtr>
      future;
  page_handler_->GetClientCertificateState(future.GetCallback());
  connectors_internals::mojom::ClientCertificateStatePtr state = future.Take();

  ASSERT_TRUE(state);
  EXPECT_EQ(
      state->policy_enabled_levels,
      std::vector<std::string>({enterprise_connectors::utils::kBrowserLevel}));
  EXPECT_TRUE(state->managed_browser_identity.is_null());
  EXPECT_TRUE(state->managed_profile_identity.is_null());
}

// Tests that `GetClientCertificateState()` omits browser-level client
// certificates for an off-the-record profile by default, and includes them
// when `kDisableBrowserClientCertificatesInIncognito` is disabled.
TEST_F(ConnectorsInternalsPageHandlerTest,
       GetClientCertificateState_OffTheRecordProfile) {
  TestingApplicationContext::GetGlobal()
      ->GetBrowserPolicyConnector()
      ->chrome_browser_cloud_management_controller()
      ->SetCertificateProvisioningServiceForTesting(
          CreateEnabledBrowserCertificateProvisioningService());

  ProfileIOS* otr_profile = profile_->GetOffTheRecordProfile();
  ASSERT_TRUE(otr_profile);

  mojo::Remote<connectors_internals::mojom::PageHandler> otr_page_handler;
  ConnectorsInternalsPageHandler otr_handler(
      otr_page_handler.BindNewPipeAndPassReceiver(), otr_profile);

  base::test::TestFuture<connectors_internals::mojom::ClientCertificateStatePtr>
      future;
  otr_page_handler->GetClientCertificateState(future.GetCallback());
  connectors_internals::mojom::ClientCertificateStatePtr state = future.Take();

  ASSERT_TRUE(state);
  EXPECT_TRUE(state->policy_enabled_levels.empty());
  EXPECT_TRUE(state->managed_browser_identity.is_null());
  EXPECT_TRUE(state->managed_profile_identity.is_null());

  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      client_certificates::features::
          kDisableBrowserClientCertificatesInIncognito);

  base::test::TestFuture<connectors_internals::mojom::ClientCertificateStatePtr>
      flag_disabled_future;
  otr_page_handler->GetClientCertificateState(
      flag_disabled_future.GetCallback());
  connectors_internals::mojom::ClientCertificateStatePtr flag_disabled_state =
      flag_disabled_future.Take();

  ASSERT_TRUE(flag_disabled_state);
  EXPECT_EQ(
      flag_disabled_state->policy_enabled_levels,
      std::vector<std::string>({enterprise_connectors::utils::kBrowserLevel}));
}

// Tests that GetClientCertificateState handles a null profile gracefully.
TEST_F(ConnectorsInternalsPageHandlerTest,
       GetClientCertificateState_NullProfile) {
  mojo::Remote<connectors_internals::mojom::PageHandler>
      null_profile_page_handler;
  ConnectorsInternalsPageHandler null_profile_handler(
      null_profile_page_handler.BindNewPipeAndPassReceiver(), nullptr);

  base::test::TestFuture<connectors_internals::mojom::ClientCertificateStatePtr>
      future;
  null_profile_page_handler->GetClientCertificateState(future.GetCallback());
  auto state = future.Take();

  ASSERT_TRUE(state);
  EXPECT_TRUE(state->policy_enabled_levels.empty());
  EXPECT_TRUE(state->managed_browser_identity.is_null());
  EXPECT_TRUE(state->managed_profile_identity.is_null());
}

// Test that `GetProvisioningDomainState` returns the PvD configurations from
// `EnterpriseProxyService`.
TEST_F(ConnectorsInternalsPageHandlerTest, GetProvisioningDomainState) {
  auto* proxy_service =
      EnterpriseProxyServiceFactoryIOS::GetForProfile(profile_.get());
  ASSERT_TRUE(proxy_service);
  TestEnterpriseProxyServiceObserver observer(proxy_service);

  static constexpr std::string_view kValidPvdResponse = R"({
    "identifier": "domain1.example.com",
    "expires": "Wed, 21 Oct 2026 07:28:00 GMT",
    "proxies": [
      {
        "protocol": "https-connect",
        "identity": "proxy1",
        "proxy": "proxy1.example.com:443"
      }
    ],
    "proxy-match": [
      {
        "proxies": ["proxy1"],
        "domains": ["*.example.com"]
      }
    ]
  })";
  test_url_loader_factory_.AddResponse(
      "https://domain1.example.com/.well-known/pvd", kValidPvdResponse);

  base::ListValue policy_domains;
  policy_domains.Append(CreatePvdPolicy("domain1.example.com"));
  profile_->GetPrefs()->SetList(enterprise_net::kProxyProvisioningDomains,
                                std::move(policy_domains));

  ASSERT_TRUE(observer.WaitForRefreshCompleted());

  base::test::TestFuture<
      connectors_internals::mojom::ProvisioningDomainStatePtr>
      future;
  page_handler_->GetProvisioningDomainState(future.GetCallback());
  auto state = future.Take();
  ASSERT_TRUE(state);

  ASSERT_EQ(state->pvd_configs.size(), 1u);
  EXPECT_EQ(state->pvd_configs[0]->pvd_id, "domain1.example.com");
  ASSERT_TRUE(state->pvd_configs[0]->expiration_time.has_value());
  base::Time expected_time;
  ASSERT_TRUE(
      base::Time::FromString("Wed, 21 Oct 2026 07:28:00 GMT", &expected_time));
  EXPECT_EQ(state->pvd_configs[0]->expiration_time.value(), expected_time);
}

// Test that `GetProvisioningDomainState` handles a null profile gracefully.
TEST_F(ConnectorsInternalsPageHandlerTest,
       GetProvisioningDomainState_NullProfile) {
  mojo::Remote<connectors_internals::mojom::PageHandler>
      null_profile_page_handler;
  ConnectorsInternalsPageHandler null_profile_handler(
      null_profile_page_handler.BindNewPipeAndPassReceiver(), nullptr);

  base::test::TestFuture<
      connectors_internals::mojom::ProvisioningDomainStatePtr>
      future;
  null_profile_page_handler->GetProvisioningDomainState(future.GetCallback());
  auto state = future.Take();

  ASSERT_TRUE(state);
  EXPECT_TRUE(state->pvd_configs.empty());
}

// Test that `RefreshProvisioningDomainConfigs` triggers a refresh on
// `EnterpriseProxyService` and resolves once the refresh completes.
TEST_F(ConnectorsInternalsPageHandlerTest, RefreshProvisioningDomainConfigs) {
  auto* proxy_service =
      EnterpriseProxyServiceFactoryIOS::GetForProfile(profile_.get());
  ASSERT_TRUE(proxy_service);
  TestEnterpriseProxyServiceObserver observer(proxy_service);

  static constexpr std::string_view kInitialPvdResponse = R"({
    "identifier": "domain1.example.com",
    "expires": "Wed, 21 Oct 2026 07:28:00 GMT",
    "proxies": [
      {
        "protocol": "https-connect",
        "identity": "proxy1",
        "proxy": "proxy1.example.com:443"
      }
    ],
    "proxy-match": [
      {
        "proxies": ["proxy1"],
        "domains": ["*.example.com"]
      }
    ]
  })";
  test_url_loader_factory_.AddResponse(
      "https://domain1.example.com/.well-known/pvd", kInitialPvdResponse);

  base::ListValue policy_domains;
  policy_domains.Append(CreatePvdPolicy("domain1.example.com"));
  profile_->GetPrefs()->SetList(enterprise_net::kProxyProvisioningDomains,
                                std::move(policy_domains));

  ASSERT_TRUE(observer.WaitForRefreshCompleted());
  observer.Reset();

  // Clear canned responses so the manual refresh request stays pending until
  // simulated.
  test_url_loader_factory_.ClearResponses();

  base::test::TestFuture<
      connectors_internals::mojom::ProvisioningDomainStatePtr>
      future;
  page_handler_->RefreshProvisioningDomainConfigs(future.GetCallback());

  ASSERT_TRUE(observer.WaitForRefreshStarted());
  EXPECT_FALSE(future.IsReady());

  static constexpr std::string_view kRefreshedPvdResponse = R"({
    "identifier": "domain1.example.com",
    "expires": "Thu, 22 Oct 2026 07:28:00 GMT",
    "proxies": [
      {
        "protocol": "https-connect",
        "identity": "proxy1",
        "proxy": "proxy1.example.com:443"
      }
    ],
    "proxy-match": [
      {
        "proxies": ["proxy1"],
        "domains": ["*.example.com"]
      }
    ]
  })";
  ASSERT_TRUE(test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://domain1.example.com/.well-known/pvd", kRefreshedPvdResponse));

  auto state = future.Take();
  ASSERT_TRUE(state);
  ASSERT_EQ(state->pvd_configs.size(), 1u);
  EXPECT_EQ(state->pvd_configs[0]->pvd_id, "domain1.example.com");
  ASSERT_TRUE(state->pvd_configs[0]->expiration_time.has_value());
  base::Time expected_time;
  ASSERT_TRUE(
      base::Time::FromString("Thu, 22 Oct 2026 07:28:00 GMT", &expected_time));
  EXPECT_EQ(state->pvd_configs[0]->expiration_time.value(), expected_time);
}

// Regression test: destroying the handler while a Mojo reply callback is still
// pending (and the remote end is still bound) must not trip Mojo's "callback
// was never run" DCHECK. This guards the member ordering in
// `ConnectorsInternalsPageHandler`, which requires `receiver_` to be destroyed
// before any member that owns pending reply callbacks.
TEST_F(ConnectorsInternalsPageHandlerTest,
       DestroyHandlerWithPendingRefreshProvisioningDomainConfigs) {
  auto* proxy_service =
      EnterpriseProxyServiceFactoryIOS::GetForProfile(profile_.get());
  ASSERT_TRUE(proxy_service);
  TestEnterpriseProxyServiceObserver observer(proxy_service);

  static constexpr char kInitialPvdResponse[] = R"({
    "identifier": "domain1.example.com",
    "expires": "Wed, 21 Oct 2026 07:28:00 GMT",
    "proxies": [
      {
        "protocol": "https-connect",
        "identity": "proxy1",
        "proxy": "proxy1.example.com:443"
      }
    ],
    "proxy-match": [
      {
        "proxies": ["proxy1"],
        "domains": ["*.example.com"]
      }
    ]
  })";
  test_url_loader_factory_.AddResponse(
      "https://domain1.example.com/.well-known/pvd", kInitialPvdResponse);

  base::ListValue policy_domains;
  policy_domains.Append(CreatePvdPolicy("domain1.example.com"));
  profile_->GetPrefs()->SetList(enterprise_net::kProxyProvisioningDomains,
                                std::move(policy_domains));

  ASSERT_TRUE(observer.WaitForRefreshCompleted());
  observer.Reset();

  // Clear canned responses so the manual refresh request stays pending and the
  // handler keeps holding the Mojo reply callback.
  test_url_loader_factory_.ClearResponses();

  base::test::TestFuture<
      connectors_internals::mojom::ProvisioningDomainStatePtr>
      future;
  page_handler_->RefreshProvisioningDomainConfigs(future.GetCallback());

  ASSERT_TRUE(observer.WaitForRefreshStarted());
  EXPECT_FALSE(future.IsReady());

  // Destroy the handler while the reply callback is pending and the remote is
  // still bound, then let Mojo process the resulting disconnection.
  handler_.reset();
  task_environment_.RunUntilIdle();

  EXPECT_FALSE(page_handler_.is_connected());
  EXPECT_FALSE(future.IsReady());
  page_handler_.reset();
}

}  // namespace
