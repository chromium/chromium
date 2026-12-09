// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/connectors_internals/connectors_internals_page_handler.h"

#include <memory>
#include <utility>
#include <vector>

#include "base/json/json_reader.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/test/values_test_util.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/enterprise/browser_management/management_service_factory.h"
#include "chrome/browser/enterprise/connectors/device_trust/device_trust_connector_service_factory.h"
#include "chrome/browser/enterprise/connectors/device_trust/device_trust_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/test/base/testing_profile.h"
#include "components/enterprise/buildflags/buildflags.h"
#include "components/enterprise/connectors/core/connectors_internals_utils.h"
#include "components/enterprise/device_trust/core/attestation/mock_attestation_service.h"
#include "components/enterprise/device_trust/core/device_trust_connector_service.h"
#include "components/enterprise/device_trust/core/device_trust_service.h"
#include "components/enterprise/device_trust/core/signals/mock_signals_service.h"
#include "components/enterprise/device_trust/core/signals/signals_service.h"
#include "components/enterprise/device_trust/prefs.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/policy/core/common/management/management_service.h"
#include "components/policy/core/common/management/scoped_management_service_override_for_testing.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "content/public/test/browser_task_environment.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/android/device_info.h"
#include "chrome/browser/enterprise/connectors/device_trust/device_trust_features.h"
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
#include "components/enterprise/device_trust/core/mock_device_trust_key_manager.h"
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

#if BUILDFLAG(ENTERPRISE_PROXY)
#include "chrome/browser/enterprise/net/enterprise_proxy_service_factory.h"
#include "components/enterprise/net/core/mock_enterprise_proxy_service.h"
#endif

#if !BUILDFLAG(IS_CHROMEOS)
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "chrome/browser/policy/chrome_browser_policy_connector.h"
#include "chrome/test/base/testing_browser_process.h"
#include "components/enterprise/browser/controller/chrome_browser_cloud_management_controller.h"
#include "components/enterprise/client_certificates/core/certificate_provisioning_service.h"
#include "components/enterprise/client_certificates/core/features.h"
#include "components/enterprise/client_certificates/core/mock_certificate_provisioning_service.h"
#endif  // !BUILDFLAG(IS_CHROMEOS)

namespace enterprise_connectors {

namespace {

using ::testing::_;
using ::testing::ElementsAre;
using ::testing::NiceMock;
using ::testing::Return;

constexpr char kSignalName[] = "test_signal_key";
constexpr char kSignalValue[] = "test_signal_value";

// The key state that the page shows when no key is loaded. ChromeOS has no
// browser-level key manager.
constexpr connectors_internals::mojom::KeyManagerInitializedValue
    kKeyStateWithoutKey =
#if BUILDFLAG(IS_CHROMEOS)
        connectors_internals::mojom::KeyManagerInitializedValue::UNSUPPORTED;
#else
        connectors_internals::mojom::KeyManagerInitializedValue::NO_KEY;
#endif  // BUILDFLAG(IS_CHROMEOS)

base::DictValue CreatePvdPolicy(const std::string& pvd_id) {
  base::DictValue policy;
  policy.Set("pvd_id", pvd_id);
  return policy;
}

class ConnectorsInternalsPageHandlerTest : public testing::Test {
 public:
  ConnectorsInternalsPageHandlerTest()
      : task_environment_(base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

  void SetUp() override {
#if BUILDFLAG(IS_ANDROID)
    // `IsDeviceTrustConnectorAndroidEnabled()` also depends on
    // `kDeviceTrustConnectorDesktopFormFactors` on desktop form factors. Pin a
    // non-desktop form factor so that these tests behave the same on all
    // Android devices.
    base::android::device_info::set_is_desktop_for_testing(false);
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
    // The real desktop key manager needs a `SystemNetworkContextManager`,
    // which unit tests don't have.
    TestingBrowserProcess::GetGlobal()
        ->browser_policy_connector()
        ->chrome_browser_cloud_management_controller()
        ->SetDeviceTrustKeyManagerForTesting(
            std::make_unique<NiceMock<test::MockDeviceTrustKeyManager>>());
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

    // `TestingProfile` doesn't create a `DeviceTrustConnectorService`, which
    // the consent metadata and `SetUpDeviceTrustService()` need.
    DeviceTrustConnectorServiceFactory::GetInstance()->SetTestingFactory(
        &profile_,
        base::BindLambdaForTesting([](content::BrowserContext* context)
                                       -> std::unique_ptr<KeyedService> {
          return std::make_unique<DeviceTrustConnectorService>(
              Profile::FromBrowserContext(context)->GetPrefs());
        }));

#if BUILDFLAG(ENTERPRISE_PROXY)
    EnterpriseProxyServiceFactory::GetInstance()->SetTestingFactory(
        &profile_,
        base::BindLambdaForTesting([](content::BrowserContext* context)
                                       -> std::unique_ptr<KeyedService> {
          return std::make_unique<
              NiceMock<enterprise_net::MockEnterpriseProxyService>>();
        }));
#endif

    handler_ = std::make_unique<ConnectorsInternalsPageHandler>(
        page_handler_.BindNewPipeAndPassReceiver(), &profile_);
  }

#if BUILDFLAG(IS_ANDROID)
  void TearDown() override {
    base::android::device_info::reset_is_desktop_for_testing();
  }
#endif  // BUILDFLAG(IS_ANDROID)

 protected:
  // Makes `DeviceTrustServiceFactory` return a real `DeviceTrustService` whose
  // signals service returns `{kSignalName: kSignalValue}`.
  void SetUpDeviceTrustService() {
    DeviceTrustServiceFactory::GetInstance()->SetTestingFactory(
        &profile_,
        base::BindLambdaForTesting([](content::BrowserContext* context)
                                       -> std::unique_ptr<KeyedService> {
          auto signals_service =
              std::make_unique<NiceMock<test::MockSignalsService>>();
          ON_CALL(*signals_service, CollectSignals(_))
              .WillByDefault(
                  [](SignalsService::CollectSignalsCallback callback) {
                    std::move(callback).Run(
                        base::DictValue().Set(kSignalName, kSignalValue));
                  });
          return std::make_unique<DeviceTrustService>(
              std::make_unique<test::MockAttestationService>(),
              std::move(signals_service),
              DeviceTrustConnectorServiceFactory::GetForProfile(
                  Profile::FromBrowserContext(context)));
        }));
  }

  // Sets the BrowserContextAwareAccessSignalsAllowlist policy.
  void SetBrowserPolicy() {
    profile_.GetTestingPrefService()->SetManagedPref(
        kBrowserContextAwareAccessSignalsAllowlistPref,
        base::ListValue().Append("https://www.example.com"));
  }

#if BUILDFLAG(IS_ANDROID)
  // Pin the flag so that these tests don't depend on its default value. Tests
  // can override it with their own `ScopedFeatureList`.
  base::test::ScopedFeatureList feature_list_{kDeviceTrustConnectorAndroid};
#endif  // BUILDFLAG(IS_ANDROID)
  content::BrowserTaskEnvironment task_environment_;
  TestingProfile profile_;
  mojo::Remote<connectors_internals::mojom::PageHandler> page_handler_;
  std::unique_ptr<ConnectorsInternalsPageHandler> handler_;
};

TEST_F(ConnectorsInternalsPageHandlerTest, GetProvisioningDomainState) {
#if BUILDFLAG(ENTERPRISE_PROXY)
  auto* mock_service = static_cast<enterprise_net::MockEnterpriseProxyService*>(
      EnterpriseProxyServiceFactory::GetForProfile(&profile_));

  const char kDebugInfo[] = R"({
    "domains": [
      {
        "policy": {
          "pvd_id": "domain1.example.com",
          "endpoints": [
            {"url": "https://proxy1.example.com", "weight": 100}
          ]
        },
        "fetched_config": {
          "identifier": "domain1.example.com",
          "expires": "Wed, 21 Oct 2026 07:28:00 GMT",
          "routes": ["route1", "route2"]
        }
      }
    ]
  })";

  std::optional<base::DictValue> debug_info =
      base::JSONReader::ReadDict(kDebugInfo, base::JSON_PARSE_RFC);
  ASSERT_TRUE(debug_info.has_value());

  EXPECT_CALL(*mock_service, GetDebugInfo())
      .WillOnce(Return(std::move(debug_info).value()));
#endif

  base::test::TestFuture<
      connectors_internals::mojom::ProvisioningDomainStatePtr>
      future;
  page_handler_->GetProvisioningDomainState(future.GetCallback());
  auto state = future.Take();

#if BUILDFLAG(ENTERPRISE_PROXY)
  ASSERT_EQ(state->pvd_configs.size(), 1u);
  EXPECT_EQ(state->pvd_configs[0]->pvd_id, "domain1.example.com");
  ASSERT_TRUE(state->pvd_configs[0]->expiration_time.has_value());
  base::Time expected_time;
  ASSERT_TRUE(
      base::Time::FromString("Wed, 21 Oct 2026 07:28:00 GMT", &expected_time));
  EXPECT_EQ(state->pvd_configs[0]->expiration_time.value(), expected_time);
#else
  EXPECT_TRUE(state->pvd_configs.empty());
#endif
}

TEST_F(ConnectorsInternalsPageHandlerTest, RefreshProvisioningDomainConfigs) {
#if BUILDFLAG(ENTERPRISE_PROXY)
  auto* mock_service = static_cast<enterprise_net::MockEnterpriseProxyService*>(
      EnterpriseProxyServiceFactory::GetForProfile(&profile_));

  // Initially not in progress, then becomes in progress after
  // ForceRefreshAllConfigs.
  EXPECT_CALL(*mock_service, ForceRefreshAllConfigs()).Times(1);
  EXPECT_CALL(*mock_service, IsRefreshInProgress())
      .WillOnce(Return(false))
      .WillOnce(Return(true))
      .WillRepeatedly(Return(false));

  base::test::TestFuture<
      connectors_internals::mojom::ProvisioningDomainStatePtr>
      future;
  page_handler_->RefreshProvisioningDomainConfigs(future.GetCallback());

  EXPECT_FALSE(future.IsReady());

  // Simulate refresh completion.
  base::DictValue debug_info;
  base::ListValue domains;
  base::DictValue domain;
  domain.Set("policy", CreatePvdPolicy("refreshed_id"));
  domains.Append(std::move(domain));
  debug_info.Set("domains", std::move(domains));

  EXPECT_CALL(*mock_service, GetDebugInfo())
      .WillOnce(Return(std::move(debug_info)));

  mock_service->NotifyObservers();

  auto state = future.Take();
  ASSERT_EQ(state->pvd_configs.size(), 1u);
  EXPECT_EQ(state->pvd_configs[0]->pvd_id, "refreshed_id");
#else
  base::test::TestFuture<
      connectors_internals::mojom::ProvisioningDomainStatePtr>
      future;
  page_handler_->RefreshProvisioningDomainConfigs(future.GetCallback());
  auto state = future.Take();
  EXPECT_TRUE(state->pvd_configs.empty());
#endif
}

#if BUILDFLAG(ENTERPRISE_PROXY)
// Regression test: destroying the handler while a Mojo reply callback is still
// held by a member (here `pvd_refresh_helper_`) must not trigger the "callback
// was never run" DCHECK. This guards against member reorderings that would
// destroy the pending callback before `receiver_`.
TEST_F(ConnectorsInternalsPageHandlerTest,
       DestroyWithPendingRefreshProvisioningDomainConfigsCallback) {
  auto* mock_service = static_cast<enterprise_net::MockEnterpriseProxyService*>(
      EnterpriseProxyServiceFactory::GetForProfile(&profile_));

  // Keep the refresh "in progress" so the reply callback stays pending.
  EXPECT_CALL(*mock_service, IsRefreshInProgress())
      .WillRepeatedly(Return(true));

  base::test::TestFuture<
      connectors_internals::mojom::ProvisioningDomainStatePtr>
      future;
  page_handler_->RefreshProvisioningDomainConfigs(future.GetCallback());
  page_handler_.FlushForTesting();
  EXPECT_FALSE(future.IsReady());

  // Destroy the handler while `page_handler_` is still bound.
  handler_.reset();
  task_environment_.RunUntilIdle();

  EXPECT_FALSE(future.IsReady());
  page_handler_.reset();
}
#endif  // BUILDFLAG(ENTERPRISE_PROXY)

#if BUILDFLAG(IS_ANDROID)
// Sets up a `DeviceTrustService` and a policy, so that only the feature check
// leads to the unsupported state.
TEST_F(ConnectorsInternalsPageHandlerTest,
       GetDeviceTrustState_FeatureDisabled) {
  base::test::ScopedFeatureList scoped_features;
  scoped_features.InitAndDisableFeature(kDeviceTrustConnectorAndroid);
  SetUpDeviceTrustService();
  SetBrowserPolicy();

  base::test::TestFuture<connectors_internals::mojom::DeviceTrustStatePtr>
      future;
  page_handler_->GetDeviceTrustState(future.GetCallback());
  auto state = future.Take();

  EXPECT_FALSE(state->is_enabled);
  EXPECT_TRUE(state->policy_enabled_levels.empty());
  EXPECT_EQ(
      state->key_info->is_key_manager_initialized,
      connectors_internals::mojom::KeyManagerInitializedValue::UNSUPPORTED);
  EXPECT_TRUE(state->signals_json.empty());
  EXPECT_FALSE(state->consent_metadata);
}

// Device Trust isn't supported on desktop form factors unless
// `kDeviceTrustConnectorDesktopFormFactors` is enabled.
TEST_F(ConnectorsInternalsPageHandlerTest,
       GetDeviceTrustState_DesktopFormFactor) {
  base::test::ScopedFeatureList scoped_features;
  scoped_features.InitWithFeatures(
      /*enabled_features=*/{kDeviceTrustConnectorAndroid},
      /*disabled_features=*/{kDeviceTrustConnectorDesktopFormFactors});
  base::android::device_info::set_is_desktop_for_testing(true);
  SetUpDeviceTrustService();
  SetBrowserPolicy();

  base::test::TestFuture<connectors_internals::mojom::DeviceTrustStatePtr>
      future;
  page_handler_->GetDeviceTrustState(future.GetCallback());
  auto state = future.Take();

  EXPECT_FALSE(state->is_enabled);
  EXPECT_TRUE(state->policy_enabled_levels.empty());
  EXPECT_EQ(
      state->key_info->is_key_manager_initialized,
      connectors_internals::mojom::KeyManagerInitializedValue::UNSUPPORTED);
  EXPECT_TRUE(state->signals_json.empty());
  EXPECT_FALSE(state->consent_metadata);
}
#endif  // BUILDFLAG(IS_ANDROID)

TEST_F(ConnectorsInternalsPageHandlerTest, GetDeviceTrustState_NoService) {
  // Without a testing factory, `DeviceTrustServiceFactory` creates no service
  // for testing profiles, so the handler is expected to gracefully return an
  // unsupported state.
  base::test::TestFuture<connectors_internals::mojom::DeviceTrustStatePtr>
      future;
  page_handler_->GetDeviceTrustState(future.GetCallback());
  auto state = future.Take();

  EXPECT_FALSE(state->is_enabled);
  EXPECT_TRUE(state->policy_enabled_levels.empty());
}

TEST_F(ConnectorsInternalsPageHandlerTest,
       GetDeviceTrustState_WithDeviceTrustService) {
  // `DeviceTrustServiceFactory` doesn't check management for testing profiles,
  // so this only makes the browser cloud-managed for the consent metadata.
  policy::ScopedManagementServiceOverrideForTesting management_override(
      policy::ManagementServiceFactory::GetForProfile(&profile_),
      policy::EnterpriseManagementAuthority::CLOUD_DOMAIN);
  SetUpDeviceTrustService();
  SetBrowserPolicy();

  base::test::TestFuture<connectors_internals::mojom::DeviceTrustStatePtr>
      future;
  page_handler_->GetDeviceTrustState(future.GetCallback());
  auto state = future.Take();

  EXPECT_TRUE(state->is_enabled);
  EXPECT_THAT(state->policy_enabled_levels, ElementsAre(utils::kBrowserLevel));
  EXPECT_EQ(state->key_info->is_key_manager_initialized, kKeyStateWithoutKey);
  EXPECT_THAT(state->signals_json, base::test::IsJson(base::DictValue().Set(
                                       kSignalName, kSignalValue)));
  ASSERT_TRUE(state->consent_metadata);
#if BUILDFLAG(IS_CHROMEOS)
  // On a managed device, ChromeOS only grants signals to the sign-in profile
  // and to affiliated profiles.
  EXPECT_FALSE(state->consent_metadata->can_collect_signals);
#else
  EXPECT_TRUE(state->consent_metadata->can_collect_signals);
#endif  // BUILDFLAG(IS_CHROMEOS)
  EXPECT_FALSE(state->consent_metadata->consent_received);
}

// The page shows the signals even if no policy enables the connector.
TEST_F(ConnectorsInternalsPageHandlerTest, GetDeviceTrustState_NoPolicy) {
  policy::ScopedManagementServiceOverrideForTesting management_override(
      policy::ManagementServiceFactory::GetForProfile(&profile_),
      policy::EnterpriseManagementAuthority::CLOUD_DOMAIN);
  SetUpDeviceTrustService();

  base::test::TestFuture<connectors_internals::mojom::DeviceTrustStatePtr>
      future;
  page_handler_->GetDeviceTrustState(future.GetCallback());
  auto state = future.Take();

  EXPECT_FALSE(state->is_enabled);
  EXPECT_TRUE(state->policy_enabled_levels.empty());
  EXPECT_EQ(state->key_info->is_key_manager_initialized, kKeyStateWithoutKey);
  EXPECT_THAT(state->signals_json, base::test::IsJson(base::DictValue().Set(
                                       kSignalName, kSignalValue)));
}

#if !BUILDFLAG(IS_CHROMEOS)
// Signals need consent when the browser isn't cloud-managed. ChromeOS has no
// consent flow for signals.
TEST_F(ConnectorsInternalsPageHandlerTest,
       GetDeviceTrustState_ConsentMetadata_MissingConsent) {
  policy::ScopedManagementServiceOverrideForTesting management_override(
      policy::ManagementServiceFactory::GetForProfile(&profile_),
      policy::EnterpriseManagementAuthority::CLOUD);
  SetUpDeviceTrustService();
  SetBrowserPolicy();

  base::test::TestFuture<connectors_internals::mojom::DeviceTrustStatePtr>
      future;
  page_handler_->GetDeviceTrustState(future.GetCallback());
  auto state = future.Take();

  ASSERT_TRUE(state->consent_metadata);
  EXPECT_FALSE(state->consent_metadata->can_collect_signals);
  EXPECT_FALSE(state->consent_metadata->consent_received);
}

TEST_F(ConnectorsInternalsPageHandlerTest,
       GetClientCertificateState_RegularProfile) {
  auto browser_service = std::make_unique<
      NiceMock<client_certificates::MockCertificateProvisioningService>>();
  client_certificates::CertificateProvisioningService::Status enabled_status(
      /*is_provisioning=*/false);
  enabled_status.is_policy_enabled = true;
  ON_CALL(*browser_service, GetCurrentStatus())
      .WillByDefault(Return(enabled_status));

  policy::ChromeBrowserCloudManagementController* controller =
      TestingBrowserProcess::GetGlobal()
          ->browser_policy_connector()
          ->chrome_browser_cloud_management_controller();
  controller->SetCertificateProvisioningServiceForTesting(
      std::move(browser_service));
  base::ScopedClosureRunner reset_provisioning_service(
      base::BindOnce(&policy::ChromeBrowserCloudManagementController::
                         SetCertificateProvisioningServiceForTesting,
                     base::Unretained(controller), nullptr));

  base::test::TestFuture<connectors_internals::mojom::ClientCertificateStatePtr>
      future;
  page_handler_->GetClientCertificateState(future.GetCallback());
  connectors_internals::mojom::ClientCertificateStatePtr state = future.Take();

  ASSERT_TRUE(state);
  EXPECT_EQ(state->policy_enabled_levels,
            std::vector<std::string>({utils::kBrowserLevel}));
  EXPECT_TRUE(state->managed_browser_identity.is_null());
  EXPECT_TRUE(state->managed_profile_identity.is_null());
}

TEST_F(ConnectorsInternalsPageHandlerTest,
       GetClientCertificateState_OffTheRecordProfile) {
  auto browser_service = std::make_unique<
      NiceMock<client_certificates::MockCertificateProvisioningService>>();
  client_certificates::CertificateProvisioningService::Status enabled_status(
      /*is_provisioning=*/false);
  enabled_status.is_policy_enabled = true;
  ON_CALL(*browser_service, GetCurrentStatus())
      .WillByDefault(Return(enabled_status));

  policy::ChromeBrowserCloudManagementController* controller =
      TestingBrowserProcess::GetGlobal()
          ->browser_policy_connector()
          ->chrome_browser_cloud_management_controller();
  controller->SetCertificateProvisioningServiceForTesting(
      std::move(browser_service));
  base::ScopedClosureRunner reset_provisioning_service(
      base::BindOnce(&policy::ChromeBrowserCloudManagementController::
                         SetCertificateProvisioningServiceForTesting,
                     base::Unretained(controller), nullptr));

  Profile* otr_profile =
      profile_.GetPrimaryOTRProfile(/*create_if_needed=*/true);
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

  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitAndDisableFeature(
        client_certificates::features::
            kDisableBrowserClientCertificatesInIncognito);

    base::test::TestFuture<
        connectors_internals::mojom::ClientCertificateStatePtr>
        flag_disabled_future;
    otr_page_handler->GetClientCertificateState(
        flag_disabled_future.GetCallback());
    connectors_internals::mojom::ClientCertificateStatePtr flag_disabled_state =
        flag_disabled_future.Take();

    ASSERT_TRUE(flag_disabled_state);
    EXPECT_EQ(flag_disabled_state->policy_enabled_levels,
              std::vector<std::string>({utils::kBrowserLevel}));
  }
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

}  // namespace

}  // namespace enterprise_connectors
