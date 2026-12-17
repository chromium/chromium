// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <ostream>
#include <string>
#include <utility>

#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "content/browser/webid/request_handler.h"
#include "content/browser/webid/request_service.h"
#include "content/browser/webid/test/delegated_idp_network_request_manager.h"
#include "content/browser/webid/test/mock_api_permission_delegate.h"
#include "content/browser/webid/test/mock_auto_reauthn_permission_delegate.h"
#include "content/browser/webid/test/mock_dialog_controller.h"
#include "content/browser/webid/test/mock_identity_registry.h"
#include "content/browser/webid/test/mock_idp_network_request_manager.h"
#include "content/browser/webid/test/mock_modal_dialog_view_delegate.h"
#include "content/browser/webid/test/mock_permission_delegate.h"
#include "content/public/browser/site_instance.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_features.h"
#include "content/public/test/navigation_simulator.h"
#include "content/test/test_render_view_host.h"
#include "content/test/test_web_contents.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "services/network/public/cpp/permissions_policy/permissions_policy_declaration.h"
#include "services/network/public/mojom/permissions_policy/permissions_policy_feature.mojom.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/webid/login_status_options.h"
#include "third_party/blink/public/mojom/webid/federated_request.mojom.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace content::webid {

namespace {

using ::testing::_;
using ::testing::NiceMock;
using ::testing::Return;
using ::testing::StrictMock;
using ApiPermissionStatus =
    FederatedIdentityApiPermissionContextDelegate::PermissionStatus;
using blink::mojom::RegisterIdpStatus;
using MediationRequirement = ::password_manager::CredentialMediationRequirement;

constexpr char kIdpUrl[] = "https://idp.example/";

class TestApiPermissionDelegate : public MockApiPermissionDelegate {
 public:
  ApiPermissionStatus GetApiPermissionStatus(
      const url::Origin& origin) override {
    return ApiPermissionStatus::GRANTED;
  }
};

class TestIdpNetworkRequestManager : public MockIdpNetworkRequestManager {
 public:
  void FetchWellKnown(const GURL& provider,
                      int brand_icon_ideal_size,
                      int brand_icon_minimum_size,
                      FetchWellKnownCallback callback) override {
    // Assume that the well-known file is not found for a registered IDP.
    IdpNetworkRequestManager::WellKnown well_known;
    FetchStatus fetch_status = {ParseStatus::kHttpNotFoundError, 404};
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(std::move(callback), fetch_status, well_known));
  }

  void FetchConfig(const GURL& provider,
                   int idp_brand_icon_ideal_size,
                   int idp_brand_icon_minimum_size,
                   FetchConfigCallback callback) override {
    IdpNetworkRequestManager::Endpoints endpoints;
    endpoints.token = GURL("https://idp.example/token");
    endpoints.accounts = GURL("https://idp.example/accounts");

    IdentityProviderMetadata idp_metadata;
    idp_metadata.config_url = provider;
    idp_metadata.idp_login_url = GURL("https://idp.example/login");
    idp_metadata.federations = {GURL("https://federation.example")};
    FetchStatus fetch_status = {ParseStatus::kSuccess, 200};
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(callback), fetch_status, endpoints,
                                  idp_metadata));
  }
};

// The never-composited guards in `RequestService` reject requests before any
// permission check or fetch runs. The permissive delegate and fake network
// manager below (and the `OnSetRequiresUserMediation()` default in
// `SwitchToNeverCompositedWebContents()`) only matter when a guard is missing:
// they let the request complete so the `NeverComposited*` tests fail on their
// expectations instead of hanging on a pending fetch or callback.
class NeverCompositedTestApiPermissionDelegate
    : public TestApiPermissionDelegate {
 public:
  bool ShouldCompleteRequestImmediately() const override { return true; }
  bool HasThirdPartyCookiesAccess(
      RenderFrameHost& host,
      const GURL& provider_url,
      const url::Origin& embedder_origin) const override {
    return true;
  }
};

class NeverCompositedTestNetworkManager
    : public NiceMock<MockIdpNetworkRequestManager> {
 public:
  void FetchWellKnown(const GURL& provider,
                      int brand_icon_ideal_size,
                      int brand_icon_minimum_size,
                      FetchWellKnownCallback callback) override {
    IdpNetworkRequestManager::WellKnown well_known;
    well_known.provider_urls = {provider};
    FetchStatus fetch_status = {ParseStatus::kSuccess, 200};
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(std::move(callback), fetch_status, well_known));
  }

  void FetchConfig(const GURL& provider,
                   int idp_brand_icon_ideal_size,
                   int idp_brand_icon_minimum_size,
                   FetchConfigCallback callback) override {
    IdpNetworkRequestManager::Endpoints endpoints;
    endpoints.token = GURL("https://idp.example/token");
    endpoints.accounts = GURL("https://idp.example/accounts");
    endpoints.disconnect = GURL("https://idp.example/disconnect");

    IdentityProviderMetadata idp_metadata;
    idp_metadata.config_url = provider;
    idp_metadata.idp_login_url = GURL("https://idp.example/login");
    idp_metadata.federations = {GURL("https://federation.example")};
    FetchStatus fetch_status = {ParseStatus::kSuccess, 200};
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(callback), fetch_status, endpoints,
                                  idp_metadata));
  }

  bool SendAccountsRequest(const url::Origin& idp_origin,
                           const GURL& accounts_url,
                           AccountsRequestCallback callback) override {
    FetchStatus fetch_status = {ParseStatus::kHttpNotFoundError, 404};
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(std::move(callback), fetch_status,
                       IdpNetworkRequestManager::AccountsResponse()));
    return true;
  }

  void SendDisconnectRequest(const GURL& disconnect_url,
                             const std::string& account_hint,
                             const std::string& client_id,
                             DisconnectCallback callback) override {
    FetchStatus fetch_status = {ParseStatus::kSuccess, 200};
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(std::move(callback), fetch_status, account_hint));
  }
};

}  // namespace

class RequestRegistryTest : public RenderViewHostImplTestHarness {
 protected:
  RequestRegistryTest() = default;
  ~RequestRegistryTest() override = default;

  void SetUp() override {
    RenderViewHostImplTestHarness::SetUp();
    test_api_permission_delegate_ =
        std::make_unique<TestApiPermissionDelegate>();
    mock_permission_delegate_ =
        std::make_unique<StrictMock<MockPermissionDelegate>>();

    std::unique_ptr<NavigationSimulator> simulator =
        NavigationSimulator::CreateRendererInitiated(GURL(kIdpUrl),
                                                     main_test_rfh());
    network::ParsedPermissionsPolicy policy(1);
    policy[0].feature =
        network::mojom::PermissionsPolicyFeature::kIdentityCredentialsGet;
    policy[0].matches_all_origins = true;
    simulator->SetPermissionsPolicyHeader(std::move(policy));
    simulator->Commit();

    mock_auto_reauthn_permission_delegate_ =
        std::make_unique<NiceMock<MockAutoReauthnPermissionDelegate>>();
    auto mock_identity_registry =
        std::make_unique<NiceMock<MockIdentityRegistry>>(
            web_contents(), /*delegate=*/nullptr, GURL(kIdpUrl));
    mock_identity_registry_ = mock_identity_registry->GetWeakPtr();
    web_contents()->SetUserData(IdentityRegistry::UserDataKey(),
                                std::move(mock_identity_registry));

    auto* service =
        RequestService::GetOrCreateForCurrentDocument(main_test_rfh());
    service->SetDelegatesForTesting(
        test_api_permission_delegate_.get(),
        mock_auto_reauthn_permission_delegate_.get(),
        mock_permission_delegate_.get(), mock_identity_registry_.get());
    service->BindFederatedRequestService(
        request_service_remote_.BindNewPipeAndPassReceiver());
    request_handler_ = service->GetOrCreateActiveRequestHandler()->GetWeakPtr();

    auto mock_dialog_controller =
        std::make_unique<NiceMock<MockDialogController>>();
    service->SetDialogControllerForTests(std::move(mock_dialog_controller));
    std::unique_ptr<TestIdpNetworkRequestManager> network_request_manager =
        std::make_unique<TestIdpNetworkRequestManager>();
    service->SetNetworkManagerForTests(std::move(network_request_manager));
  }

  void TearDown() override {
    request_handler_ = nullptr;
    mock_identity_registry_ = nullptr;
    request_service_remote_.reset();
    RenderViewHostImplTestHarness::TearDown();
  }

  void ConfigureServiceForNeverCompositedTest(RequestService* service) {
    service->SetDelegatesForTesting(
        never_composited_api_permission_delegate_.get(),
        mock_auto_reauthn_permission_delegate_.get(),
        mock_permission_delegate_.get(), mock_identity_registry_.get());
    service->SetDialogControllerForTests(
        std::make_unique<NiceMock<MockDialogController>>());
    service->SetNetworkManagerForTests(
        std::make_unique<NeverCompositedTestNetworkManager>());
  }

  RequestService* SwitchToNeverCompositedWebContents() {
    request_handler_ = nullptr;
    mock_identity_registry_ = nullptr;
    request_service_remote_.reset();

    never_composited_api_permission_delegate_ =
        std::make_unique<NeverCompositedTestApiPermissionDelegate>();
    ON_CALL(*mock_permission_delegate_, OnSetRequiresUserMediation(_, _))
        .WillByDefault(::testing::WithArg<1>(
            [](base::OnceClosure callback) { std::move(callback).Run(); }));

    scoped_refptr<SiteInstance> site_instance =
        SiteInstance::Create(browser_context());
    site_instance->GetOrCreateProcessForTesting()->Init();
    WebContents::CreateParams params(browser_context(),
                                     std::move(site_instance));
    params.initially_hidden = true;
    params.is_never_composited = true;
    SetContents(base::WrapUnique(TestWebContents::Create(params)));
    EXPECT_TRUE(web_contents()->IsNeverComposited());

    std::unique_ptr<NavigationSimulator> simulator =
        NavigationSimulator::CreateRendererInitiated(GURL(kIdpUrl),
                                                     main_test_rfh());
    network::ParsedPermissionsPolicy policy(1);
    policy[0].feature =
        network::mojom::PermissionsPolicyFeature::kIdentityCredentialsGet;
    policy[0].matches_all_origins = true;
    simulator->SetPermissionsPolicyHeader(std::move(policy));
    simulator->Commit();

    auto mock_identity_registry =
        std::make_unique<NiceMock<MockIdentityRegistry>>(
            web_contents(), /*delegate=*/nullptr, GURL(kIdpUrl));
    mock_identity_registry_ = mock_identity_registry->GetWeakPtr();
    web_contents()->SetUserData(IdentityRegistry::UserDataKey(),
                                std::move(mock_identity_registry));

    auto* service =
        RequestService::GetOrCreateForCurrentDocument(main_test_rfh());
    ConfigureServiceForNeverCompositedTest(service);
    service->BindFederatedRequestService(
        request_service_remote_.BindNewPipeAndPassReceiver());
    return service;
  }

 protected:
  base::test::ScopedFeatureList feature_list_;

  mojo::Remote<blink::mojom::FederatedRequestService> request_service_remote_;
  base::WeakPtr<RequestHandler> request_handler_;

  std::unique_ptr<TestApiPermissionDelegate> test_api_permission_delegate_;
  std::unique_ptr<NeverCompositedTestApiPermissionDelegate>
      never_composited_api_permission_delegate_;
  std::unique_ptr<StrictMock<MockPermissionDelegate>> mock_permission_delegate_;
  std::unique_ptr<NiceMock<MockAutoReauthnPermissionDelegate>>
      mock_auto_reauthn_permission_delegate_;
  base::WeakPtr<MockIdentityRegistry> mock_identity_registry_ = nullptr;
};

// Test Registering an IdP successfully.
TEST_F(RequestRegistryTest, RegistersIdPSuccessfully) {
  GURL configURL = GURL(kIdpUrl);

  feature_list_.InitAndEnableFeature(features::kFedCmIdPRegistration);

  EXPECT_CALL(*mock_permission_delegate_, RegisterIdP(_)).WillOnce(Return());

  base::RunLoop loop;
  request_service_remote_->RegisterIdP(
      std::move(configURL),
      base::BindLambdaForTesting([&loop](RegisterIdpStatus result) {
        EXPECT_EQ(RegisterIdpStatus::kSuccess, result);
        loop.Quit();
      }));
  loop.Run();
}

// Test Registering an IdP without the feature enabled.
TEST_F(RequestRegistryTest, RegistersWithoutFeature) {
  GURL configURL = GURL(kIdpUrl);

  base::RunLoop loop;
  request_service_remote_->RegisterIdP(
      std::move(configURL),
      base::BindLambdaForTesting([&loop](RegisterIdpStatus result) {
        EXPECT_EQ(RegisterIdpStatus::kErrorFeatureDisabled, result);
        loop.Quit();
      }));
  loop.Run();
}

// Test Registering a configURL of a different origin.
TEST_F(RequestRegistryTest, RegistersCrossOriginNotAllowed) {
  GURL configURL = GURL("https://another.example");

  feature_list_.InitAndEnableFeature(features::kFedCmIdPRegistration);

  base::RunLoop loop;
  request_service_remote_->RegisterIdP(
      std::move(configURL),
      base::BindLambdaForTesting([&loop](RegisterIdpStatus result) {
        EXPECT_EQ(RegisterIdpStatus::kErrorCrossOriginConfig, result);
        loop.Quit();
      }));
  loop.Run();
}

// Test Unregistering an IdP without the feature enabled.
TEST_F(RequestRegistryTest, UnregistersWithoutFeature) {
  GURL configURL = GURL(kIdpUrl);

  // no call to the mock_permission_delegate_ (which is a strict)
  // mock) expected.

  base::RunLoop loop;
  request_service_remote_->UnregisterIdP(
      std::move(configURL), base::BindLambdaForTesting([&loop](bool result) {
        EXPECT_EQ(false, result);
        loop.Quit();
      }));
  loop.Run();
}

// Test Unregistering an IdP with the feature enabled but for a different
// origin.
TEST_F(RequestRegistryTest, UnregisterAcrossOrigin) {
  GURL configURL = GURL("https://another.example");

  feature_list_.InitAndEnableFeature(features::kFedCmIdPRegistration);

  // no call to the mock_permission_delegate_ (which is a strict)
  // mock) expected.
  base::RunLoop loop;
  request_service_remote_->UnregisterIdP(
      std::move(configURL), base::BindLambdaForTesting([&loop](bool result) {
        EXPECT_EQ(false, result);
        loop.Quit();
      }));
  loop.Run();
}

// Test Unregistering an IdP Successfully.
TEST_F(RequestRegistryTest, UnregistersIdP) {
  GURL configURL = GURL(kIdpUrl);

  feature_list_.InitAndEnableFeature(features::kFedCmIdPRegistration);

  EXPECT_CALL(*mock_permission_delegate_, UnregisterIdP(_)).WillOnce(Return());

  base::RunLoop loop;
  request_service_remote_->UnregisterIdP(
      std::move(configURL), base::BindLambdaForTesting([&loop](bool result) {
        EXPECT_EQ(true, result);
        loop.Quit();
      }));
  loop.Run();
}

// Test Registering an IdP via FederatedRequestService.
TEST_F(RequestRegistryTest, RequestServiceRegisterIdP) {
  GURL config_url = GURL(kIdpUrl);

  feature_list_.InitAndEnableFeature(features::kFedCmIdPRegistration);

  EXPECT_CALL(*mock_permission_delegate_, RegisterIdP(_)).WillOnce(Return());

  base::RunLoop loop;
  request_service_remote_->RegisterIdP(
      std::move(config_url),
      base::BindLambdaForTesting([&loop](RegisterIdpStatus result) {
        EXPECT_EQ(RegisterIdpStatus::kSuccess, result);
        loop.Quit();
      }));
  loop.Run();
}

// Test Unregistering an IdP via FederatedRequestService.
TEST_F(RequestRegistryTest, RequestServiceUnregisterIdP) {
  GURL config_url = GURL(kIdpUrl);

  feature_list_.InitAndEnableFeature(features::kFedCmIdPRegistration);

  EXPECT_CALL(*mock_permission_delegate_, UnregisterIdP(_)).WillOnce(Return());

  base::RunLoop loop;
  request_service_remote_->UnregisterIdP(
      std::move(config_url), base::BindLambdaForTesting([&loop](bool result) {
        EXPECT_EQ(true, result);
        loop.Quit();
      }));
  loop.Run();
}

// Test SetIdpSigninStatus via FederatedRequestService.
TEST_F(RequestRegistryTest, RequestServiceSetIdpSigninStatus) {
  url::Origin origin = url::Origin::Create(GURL(kIdpUrl));

  EXPECT_CALL(*mock_permission_delegate_, SetIdpSigninStatus(origin, true, _))
      .WillOnce(Return());

  base::RunLoop loop;
  request_service_remote_->SetIdpSigninStatus(
      origin, blink::mojom::IdpSigninStatus::kSignedIn, std::nullopt,
      base::BindLambdaForTesting([&loop]() { loop.Quit(); }));
  loop.Run();
}

// Test PreventSilentAccess via FederatedRequestService.
TEST_F(RequestRegistryTest, RequestServicePreventSilentAccess) {
  EXPECT_CALL(*mock_auto_reauthn_permission_delegate_,
              SetRequiresUserMediation(_, true))
      .WillOnce(Return());
  EXPECT_CALL(*mock_permission_delegate_, OnSetRequiresUserMediation(_, _))
      .WillOnce(::testing::WithArg<1>(
          [](base::OnceClosure callback) { std::move(callback).Run(); }));

  base::RunLoop loop;
  request_service_remote_->PreventSilentAccess(
      base::BindLambdaForTesting([&loop]() { loop.Quit(); }));
  loop.Run();
}

// Test RequestUserInfo via FederatedRequestService.
TEST_F(RequestRegistryTest, RequestServiceRequestUserInfoFailure) {
  // Append a child frame (iframe) with identity-credentials-get policy.
  network::ParsedPermissionsPolicy frame_policy(1);
  frame_policy[0].feature =
      network::mojom::PermissionsPolicyFeature::kIdentityCredentialsGet;
  frame_policy[0].matches_all_origins = true;
  frame_policy[0].matches_opaque_src = false;
  TestRenderFrameHost* child_rfh =
      static_cast<TestRenderFrameHost*>(web_contents()->GetPrimaryMainFrame())
          ->AppendChildWithPolicy("child_frame", frame_policy);

  // Navigate child frame to same-origin with IDP.
  auto simulator =
      NavigationSimulator::CreateRendererInitiated(GURL(kIdpUrl), child_rfh);
  simulator->Commit();
  child_rfh =
      static_cast<TestRenderFrameHost*>(simulator->GetFinalRenderFrameHost());

  // Set up child service and bind Mojo interfaces.
  mojo::Remote<blink::mojom::FederatedRequestService>
      child_request_service_remote;

  auto* child_service =
      RequestService::GetOrCreateForCurrentDocument(child_rfh);
  child_service->SetDelegatesForTesting(
      test_api_permission_delegate_.get(),
      mock_auto_reauthn_permission_delegate_.get(),
      mock_permission_delegate_.get(), mock_identity_registry_.get());

  child_service->BindFederatedRequestService(
      child_request_service_remote.BindNewPipeAndPassReceiver());

  auto provider = blink::mojom::IdentityProviderConfig::New();
  provider->config_url = GURL(kIdpUrl);
  provider->client_id = "client_id";

  EXPECT_CALL(*mock_permission_delegate_, GetIdpSigninStatus(_))
      .WillOnce(Return(false));

  base::RunLoop loop;
  child_request_service_remote->RequestUserInfo(
      std::move(provider),
      base::BindLambdaForTesting(
          [&loop](blink::mojom::RequestUserInfoResultPtr result) {
            EXPECT_TRUE(result->is_status());
            EXPECT_EQ(blink::mojom::RequestUserInfoStatus::kError,
                      result->get_status());
            loop.Quit();
          }));
  loop.Run();
}

// Test RequestUserInfo with denied Permissions Policy.
TEST_F(RequestRegistryTest,
       RequestServiceRequestUserInfoPermissionsPolicyDenied) {
  // Append a child frame (iframe) but do NOT delegate identity-credentials-get.
  // This means the feature will be disabled for this iframe.
  network::ParsedPermissionsPolicy frame_policy(1);
  frame_policy[0].feature =
      network::mojom::PermissionsPolicyFeature::kIdentityCredentialsGet;
  frame_policy[0].matches_all_origins = false;  // Denied!
  frame_policy[0].matches_opaque_src = false;
  TestRenderFrameHost* child_rfh =
      static_cast<TestRenderFrameHost*>(web_contents()->GetPrimaryMainFrame())
          ->AppendChildWithPolicy("child_frame", frame_policy);

  // Navigate child frame to same-origin with IDP.
  auto simulator =
      NavigationSimulator::CreateRendererInitiated(GURL(kIdpUrl), child_rfh);
  simulator->Commit();
  child_rfh =
      static_cast<TestRenderFrameHost*>(simulator->GetFinalRenderFrameHost());

  // Set up child service and bind Mojo interfaces.
  mojo::Remote<blink::mojom::FederatedRequestService>
      child_request_service_remote;

  auto* child_service =
      RequestService::GetOrCreateForCurrentDocument(child_rfh);
  child_service->SetDelegatesForTesting(
      test_api_permission_delegate_.get(),
      mock_auto_reauthn_permission_delegate_.get(),
      mock_permission_delegate_.get(), mock_identity_registry_.get());

  child_service->BindFederatedRequestService(
      child_request_service_remote.BindNewPipeAndPassReceiver());

  auto provider = blink::mojom::IdentityProviderConfig::New();
  provider->config_url = GURL(kIdpUrl);
  provider->client_id = "client_id";

  mojo::test::BadMessageObserver bad_message_observer;
  child_request_service_remote->RequestUserInfo(std::move(provider),
                                                base::DoNothing());

  EXPECT_EQ("identity-credentials-get permissions policy not enabled",
            bad_message_observer.WaitForBadMessage());
}

// Test that SetIdpSigninStatus with an invalid picture URL triggers a Bad
// Message report.
TEST_F(RequestRegistryTest, SetIdpSigninStatusInvalidPictureUrl) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(features::kFedCmLightweightMode);

  url::Origin origin = url::Origin::Create(GURL(kIdpUrl));

  // Create LoginStatusOptions with an invalid picture URL
  blink::common::webid::LoginStatusOptions options;
  blink::common::webid::LoginStatusAccount account;
  account.id = "id";
  account.email = "email";
  account.name = "name";
  account.picture = GURL("invalid_url");  // Invalid!
  options.accounts.push_back(account);

  mojo::test::BadMessageObserver bad_message_observer;
  request_service_remote_->SetIdpSigninStatus(
      origin, blink::mojom::IdpSigninStatus::kSignedIn, std::move(options),
      base::DoNothing());

  EXPECT_THAT(bad_message_observer.WaitForBadMessage(),
              testing::HasSubstr("VALIDATION_ERROR_DESERIALIZATION_FAILED"));
}

// Test that SetIdpSigninStatus with an insecure picture URL triggers a Bad
// Message report.
TEST_F(RequestRegistryTest, SetIdpSigninStatusInsecurePictureUrl) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(features::kFedCmLightweightMode);

  url::Origin origin = url::Origin::Create(GURL(kIdpUrl));

  // Create LoginStatusOptions with an insecure picture URL (plain http)
  blink::common::webid::LoginStatusOptions options;
  blink::common::webid::LoginStatusAccount account;
  account.id = "id";
  account.email = "email";
  account.name = "name";
  account.picture = GURL("http://insecure.example/picture.png");  // Insecure!
  options.accounts.push_back(account);

  mojo::test::BadMessageObserver bad_message_observer;
  request_service_remote_->SetIdpSigninStatus(
      origin, blink::mojom::IdpSigninStatus::kSignedIn, std::move(options),
      base::DoNothing());

  EXPECT_THAT(bad_message_observer.WaitForBadMessage(),
              testing::HasSubstr("VALIDATION_ERROR_DESERIALIZATION_FAILED"));
}

// Test that CloseModalDialogView via FederatedRequestService Mojo remote
// notifies IdentityRegistry.
TEST_F(RequestRegistryTest, RequestServiceCloseModalDialogView) {
  base::RunLoop run_loop;
  url::Origin origin = url::Origin::Create(GURL(kIdpUrl));
  EXPECT_CALL(*mock_identity_registry_, NotifyClose(origin))
      .WillOnce([&run_loop]() { run_loop.Quit(); });

  request_service_remote_->CloseModalDialogView();

  run_loop.Run();
}

// Test that calling StartTokenRequest with from_idp_registration_api as true
// when the feature is disabled resolves with a normal error instead of a bad
// message.
TEST_F(RequestRegistryTest, StartTokenRequestFromIdpRegistrationDisabled) {
  // Feature is disabled by default.
  std::vector<blink::mojom::IdentityProviderGetParametersPtr> idp_get_params;
  auto get_params = blink::mojom::IdentityProviderGetParameters::New();
  auto provider = blink::mojom::IdentityProviderRequestOptions::New();
  provider->config = blink::mojom::IdentityProviderConfig::New();
  provider->config->from_idp_registration_api = true;
  get_params->providers.push_back(std::move(provider));
  idp_get_params.push_back(std::move(get_params));

  EXPECT_CALL(*mock_permission_delegate_, RemoveIdpSigninStatusObserver(_))
      .WillOnce(Return());

  mojo::Remote<blink::mojom::FederatedRequest> request_remote;
  base::RunLoop run_loop;
  request_service_remote_->StartTokenRequest(
      std::move(idp_get_params), MediationRequirement::kOptional,
      request_remote.BindNewPipeAndPassReceiver(),
      base::BindLambdaForTesting(
          [&run_loop](
              blink::mojom::FederatedRequestService::StartTokenRequestResult
                  result) {
            EXPECT_FALSE(result.has_value());
            EXPECT_EQ(blink::mojom::RequestTokenStatus::kError,
                      result.error()->status);
            run_loop.Quit();
          }));
  run_loop.Run();
}

// Test that calling StartTokenRequest with from_idp_registration_api as true
// and a non-empty config_url triggers a Bad Message.
TEST_F(RequestRegistryTest, StartTokenRequestFromIdpRegistrationNonEmptyUrl) {
  feature_list_.InitAndEnableFeature(features::kFedCmIdPRegistration);

  std::vector<blink::mojom::IdentityProviderGetParametersPtr> idp_get_params;
  auto get_params = blink::mojom::IdentityProviderGetParameters::New();
  auto provider = blink::mojom::IdentityProviderRequestOptions::New();
  provider->config = blink::mojom::IdentityProviderConfig::New();
  provider->config->from_idp_registration_api = true;
  provider->config->config_url = GURL(kIdpUrl);
  get_params->providers.push_back(std::move(provider));
  idp_get_params.push_back(std::move(get_params));

  mojo::test::BadMessageObserver bad_message_observer;
  mojo::Remote<blink::mojom::FederatedRequest> request_remote;
  request_service_remote_->StartTokenRequest(
      std::move(idp_get_params), MediationRequirement::kOptional,
      request_remote.BindNewPipeAndPassReceiver(), base::DoNothing());

  EXPECT_EQ("config_url must be empty for registered providers.",
            bad_message_observer.WaitForBadMessage());
}

TEST_F(RequestRegistryTest, NeverCompositedRejectsSetIdpSigninStatus) {
  SwitchToNeverCompositedWebContents();
  url::Origin origin = url::Origin::Create(GURL(kIdpUrl));

  EXPECT_CALL(*mock_permission_delegate_, SetIdpSigninStatus(_, _, _)).Times(0);

  base::RunLoop loop;
  request_service_remote_->SetIdpSigninStatus(
      origin, blink::mojom::IdpSigninStatus::kSignedIn, std::nullopt,
      base::BindLambdaForTesting([&loop]() { loop.Quit(); }));
  loop.Run();
}

TEST_F(RequestRegistryTest, NeverCompositedRejectsStartTokenRequest) {
  SwitchToNeverCompositedWebContents();

  std::vector<blink::mojom::IdentityProviderGetParametersPtr> idp_get_params;
  auto get_params = blink::mojom::IdentityProviderGetParameters::New();
  get_params->mode = blink::mojom::RpMode::kPassive;
  auto provider = blink::mojom::IdentityProviderRequestOptions::New();
  provider->config = blink::mojom::IdentityProviderConfig::New();
  provider->config->config_url = GURL(kIdpUrl);
  provider->config->client_id = "client_id";
  get_params->providers.push_back(std::move(provider));
  idp_get_params.push_back(std::move(get_params));

  EXPECT_CALL(*mock_permission_delegate_, SetIdpSigninStatus(_, _, _)).Times(0);

  mojo::Remote<blink::mojom::FederatedRequest> request_remote;
  base::RunLoop loop;
  request_service_remote_->StartTokenRequest(
      std::move(idp_get_params), MediationRequirement::kOptional,
      request_remote.BindNewPipeAndPassReceiver(),
      base::BindLambdaForTesting(
          [&loop](blink::mojom::FederatedRequestService::StartTokenRequestResult
                      result) {
            EXPECT_FALSE(result.has_value());
            EXPECT_EQ(blink::mojom::RequestTokenStatus::kError,
                      result.error()->status);
            loop.Quit();
          }));
  loop.Run();
}

TEST_F(RequestRegistryTest,
       NeverCompositedRejectsStartTokenRequestFromNavigation) {
  RequestService* service = SwitchToNeverCompositedWebContents();

  std::vector<blink::mojom::IdentityProviderGetParametersPtr> idp_get_params;
  auto get_params = blink::mojom::IdentityProviderGetParameters::New();
  get_params->mode = blink::mojom::RpMode::kPassive;
  auto provider = blink::mojom::IdentityProviderRequestOptions::New();
  provider->config = blink::mojom::IdentityProviderConfig::New();
  provider->config->config_url = GURL(kIdpUrl);
  provider->config->client_id = "client_id";
  get_params->providers.push_back(std::move(provider));
  idp_get_params.push_back(std::move(get_params));

  EXPECT_CALL(*mock_permission_delegate_, SetIdpSigninStatus(_, _, _)).Times(0);

  // The never-composited guard runs `callback` synchronously before returning.
  bool callback_ran = false;
  bool started = service->StartTokenRequestFromNavigation(
      std::move(idp_get_params), MediationRequirement::kOptional,
      /*navigation_handle=*/nullptr, GURL(),
      base::BindLambdaForTesting(
          [&callback_ran](blink::mojom::RequestTokenStatus status,
                          const std::optional<GURL>& selected_idp_config_url,
                          std::optional<base::Value> token,
                          blink::mojom::TokenErrorPtr error,
                          bool is_auto_selected) {
            EXPECT_EQ(blink::mojom::RequestTokenStatus::kError, status);
            callback_ran = true;
          }));
  EXPECT_FALSE(started);
  EXPECT_TRUE(callback_ran);
}

TEST_F(RequestRegistryTest, NeverCompositedRejectsRequestUserInfo) {
  SwitchToNeverCompositedWebContents();

  network::ParsedPermissionsPolicy frame_policy(1);
  frame_policy[0].feature =
      network::mojom::PermissionsPolicyFeature::kIdentityCredentialsGet;
  frame_policy[0].matches_all_origins = true;
  frame_policy[0].matches_opaque_src = false;
  TestRenderFrameHost* child_rfh =
      static_cast<TestRenderFrameHost*>(web_contents()->GetPrimaryMainFrame())
          ->AppendChildWithPolicy("child_frame", frame_policy);

  std::unique_ptr<NavigationSimulator> simulator =
      NavigationSimulator::CreateRendererInitiated(GURL(kIdpUrl), child_rfh);
  simulator->Commit();
  child_rfh =
      static_cast<TestRenderFrameHost*>(simulator->GetFinalRenderFrameHost());

  mojo::Remote<blink::mojom::FederatedRequestService>
      child_request_service_remote;
  auto* child_service =
      RequestService::GetOrCreateForCurrentDocument(child_rfh);
  ConfigureServiceForNeverCompositedTest(child_service);
  child_service->BindFederatedRequestService(
      child_request_service_remote.BindNewPipeAndPassReceiver());

  auto provider = blink::mojom::IdentityProviderConfig::New();
  provider->config_url = GURL(kIdpUrl);
  provider->client_id = "client_id";

  EXPECT_CALL(*mock_permission_delegate_, SetIdpSigninStatus(_, _, _)).Times(0);

  base::RunLoop loop;
  child_request_service_remote->RequestUserInfo(
      std::move(provider),
      base::BindLambdaForTesting(
          [&loop](blink::mojom::RequestUserInfoResultPtr result) {
            EXPECT_TRUE(result->is_status());
            EXPECT_EQ(blink::mojom::RequestUserInfoStatus::kError,
                      result->get_status());
            loop.Quit();
          }));
  loop.Run();
}

TEST_F(RequestRegistryTest, NeverCompositedRejectsRegisterIdP) {
  // Enable the feature before the test renderer process starts.
  feature_list_.InitAndEnableFeature(features::kFedCmIdPRegistration);
  SwitchToNeverCompositedWebContents();

  EXPECT_CALL(*mock_permission_delegate_, RegisterIdP(_)).Times(0);

  base::RunLoop loop;
  request_service_remote_->RegisterIdP(
      GURL(kIdpUrl),
      base::BindLambdaForTesting([&loop](RegisterIdpStatus result) {
        EXPECT_EQ(RegisterIdpStatus::kErrorNoTransientActivation, result);
        loop.Quit();
      }));
  loop.Run();
}

TEST_F(RequestRegistryTest, NeverCompositedRejectsUnregisterIdP) {
  // Enable the feature before the test renderer process starts.
  feature_list_.InitAndEnableFeature(features::kFedCmIdPRegistration);
  SwitchToNeverCompositedWebContents();

  EXPECT_CALL(*mock_permission_delegate_, UnregisterIdP(_)).Times(0);

  base::RunLoop loop;
  request_service_remote_->UnregisterIdP(
      GURL(kIdpUrl), base::BindLambdaForTesting([&loop](bool result) {
        EXPECT_FALSE(result);
        loop.Quit();
      }));
  loop.Run();
}

TEST_F(RequestRegistryTest, NeverCompositedRejectsPreventSilentAccess) {
  SwitchToNeverCompositedWebContents();

  EXPECT_CALL(*mock_auto_reauthn_permission_delegate_,
              SetRequiresUserMediation(_, _))
      .Times(0);
  EXPECT_CALL(*mock_permission_delegate_, OnSetRequiresUserMediation(_, _))
      .Times(0);

  base::RunLoop loop;
  request_service_remote_->PreventSilentAccess(
      base::BindLambdaForTesting([&loop]() { loop.Quit(); }));
  loop.Run();
}

TEST_F(RequestRegistryTest, NeverCompositedRejectsDisconnect) {
  SwitchToNeverCompositedWebContents();

  auto options = blink::mojom::IdentityCredentialDisconnectOptions::New();
  options->config = blink::mojom::IdentityProviderConfig::New();
  options->config->config_url = GURL(kIdpUrl);
  options->config->client_id = "client_id";
  options->account_hint = "account_id";

  EXPECT_CALL(*mock_permission_delegate_, RevokeSharingPermission(_, _, _, _))
      .Times(0);

  base::RunLoop loop;
  request_service_remote_->Disconnect(
      std::move(options),
      base::BindLambdaForTesting(
          [&loop](blink::mojom::DisconnectStatus status) {
            EXPECT_EQ(blink::mojom::DisconnectStatus::kError, status);
            loop.Quit();
          }));
  loop.Run();
}

TEST_F(RequestRegistryTest,
       NeverCompositedOuterWebContentsRejectsInnerWebContents) {
  SwitchToNeverCompositedWebContents();

  TestRenderFrameHost* child_rfh = main_test_rfh()->AppendChild("child");

  scoped_refptr<SiteInstance> inner_site_instance =
      SiteInstance::Create(browser_context());
  inner_site_instance->GetOrCreateProcessForTesting()->Init();
  WebContents::CreateParams inner_params(browser_context(),
                                         std::move(inner_site_instance));
  std::unique_ptr<TestWebContents> inner_contents =
      base::WrapUnique(TestWebContents::Create(inner_params));
  TestWebContents* inner_contents_ptr = inner_contents.get();
  ASSERT_FALSE(inner_contents_ptr->IsNeverComposited());

  contents()->AttachInnerWebContents(std::move(inner_contents), child_rfh,
                                     /*is_full_page=*/false);
  ASSERT_EQ(web_contents(), inner_contents_ptr->GetOutermostWebContents());

  std::unique_ptr<NavigationSimulator> simulator =
      NavigationSimulator::CreateRendererInitiated(
          GURL(kIdpUrl), inner_contents_ptr->GetPrimaryMainFrame());
  network::ParsedPermissionsPolicy policy(1);
  policy[0].feature =
      network::mojom::PermissionsPolicyFeature::kIdentityCredentialsGet;
  policy[0].matches_all_origins = true;
  simulator->SetPermissionsPolicyHeader(std::move(policy));
  simulator->Commit();

  mojo::Remote<blink::mojom::FederatedRequestService>
      inner_request_service_remote;
  auto* inner_service = RequestService::GetOrCreateForCurrentDocument(
      inner_contents_ptr->GetPrimaryMainFrame());
  ConfigureServiceForNeverCompositedTest(inner_service);
  inner_service->BindFederatedRequestService(
      inner_request_service_remote.BindNewPipeAndPassReceiver());

  EXPECT_CALL(*mock_permission_delegate_, SetIdpSigninStatus(_, _, _)).Times(0);

  {
    url::Origin origin = url::Origin::Create(GURL(kIdpUrl));
    base::RunLoop loop;
    inner_request_service_remote->SetIdpSigninStatus(
        origin, blink::mojom::IdpSigninStatus::kSignedIn, std::nullopt,
        base::BindLambdaForTesting([&loop]() { loop.Quit(); }));
    loop.Run();
  }

  {
    std::vector<blink::mojom::IdentityProviderGetParametersPtr> idp_get_params;
    auto get_params = blink::mojom::IdentityProviderGetParameters::New();
    get_params->mode = blink::mojom::RpMode::kPassive;
    auto provider = blink::mojom::IdentityProviderRequestOptions::New();
    provider->config = blink::mojom::IdentityProviderConfig::New();
    provider->config->config_url = GURL(kIdpUrl);
    provider->config->client_id = "client_id";
    get_params->providers.push_back(std::move(provider));
    idp_get_params.push_back(std::move(get_params));

    mojo::Remote<blink::mojom::FederatedRequest> request_remote;
    base::RunLoop loop;
    inner_request_service_remote->StartTokenRequest(
        std::move(idp_get_params), MediationRequirement::kOptional,
        request_remote.BindNewPipeAndPassReceiver(),
        base::BindLambdaForTesting(
            [&loop](
                blink::mojom::FederatedRequestService::StartTokenRequestResult
                    result) {
              EXPECT_FALSE(result.has_value());
              EXPECT_EQ(blink::mojom::RequestTokenStatus::kError,
                        result.error()->status);
              loop.Quit();
            }));
    loop.Run();
  }
}

}  // namespace content::webid
