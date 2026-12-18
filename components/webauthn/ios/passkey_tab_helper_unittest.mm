// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "components/webauthn/ios/passkey_tab_helper.h"

#import <cstdint>
#import <string_view>
#import <vector>

#import "base/base64.h"
#import "base/containers/span.h"
#import "base/functional/callback_helpers.h"
#import "base/rand_util.h"
#import "base/run_loop.h"
#import "base/strings/string_number_conversions.h"
#import "base/strings/string_view_util.h"
#import "base/strings/utf_string_conversions.h"
#import "base/test/bind.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/run_until.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/test_future.h"
#import "components/autofill/ios/browser/autofill_java_script_feature.h"
#import "components/autofill/ios/browser/autofill_util.h"
#import "components/autofill/ios/form_util/child_frame_registrar.h"
#import "components/password_manager/core/browser/mock_password_manager.h"
#import "components/password_manager/core/browser/password_manager_metrics_util.h"
#import "components/password_manager/core/browser/password_store/password_form_converters.h"
#import "components/password_manager/core/browser/password_store/test_password_store.h"
#import "components/password_manager/ios/ios_password_manager_driver_factory.h"
#import "components/password_manager/ios/shared_password_controller.h"
#import "components/sync/protocol/webauthn_credential_specifics.pb.h"
#import "components/trusted_vault/trusted_vault_key_and_version.h"
#import "components/webauthn/core/browser/device_authorization/device_authorization_features.h"
#import "components/webauthn/core/browser/device_authorization/device_authorization_types.h"
#import "components/webauthn/core/browser/passkey_change_quota_tracker.h"
#import "components/webauthn/core/browser/passkey_model.h"
#import "components/webauthn/core/browser/passkey_model_utils.h"
#import "components/webauthn/core/browser/test_passkey_model.h"
#import "components/webauthn/ios/fake_ios_passkey_client.h"
#import "components/webauthn/ios/features.h"
#import "components/webauthn/ios/ios_webauthn_credentials_delegate.h"
#import "components/webauthn/ios/ios_webauthn_credentials_delegate_factory.h"
#import "components/webauthn/ios/passkey_java_script_feature.h"
#import "components/webauthn/ios/passkey_test_util.h"
#import "crypto/keypair.h"
#import "device/fido/public/features.h"
#import "device/fido/public/fido_constants.h"
#import "ios/web/public/js_messaging/script_message.h"
#import "ios/web/public/navigation/navigation_item.h"
#import "ios/web/public/navigation/navigation_manager.h"
#import "ios/web/public/security/security_style.h"
#import "ios/web/public/security/ssl_status.h"
#import "ios/web/public/test/fakes/fake_browser_state.h"
#import "ios/web/public/test/fakes/fake_web_client.h"
#import "ios/web/public/test/fakes/fake_web_frame.h"
#import "ios/web/public/test/fakes/fake_web_frames_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/js_test_util.h"
#import "ios/web/public/test/scoped_testing_web_client.h"
#import "ios/web/public/test/web_task_environment.h"
#import "net/cert/cert_status_flags.h"
#import "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#import "services/network/test/test_url_loader_factory.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "url/origin.h"

namespace webauthn {

using PasskeyTabHelper::WebAuthenticationIOSContentAreaEvent::kCancelRequested;
using PasskeyTabHelper::WebAuthenticationIOSContentAreaEvent::kCreateRequested;
using PasskeyTabHelper::WebAuthenticationIOSContentAreaEvent::
    kCreateResolvedGpm;
using PasskeyTabHelper::WebAuthenticationIOSContentAreaEvent::
    kCreateResolvedNonGpm;
using PasskeyTabHelper::WebAuthenticationIOSContentAreaEvent::kGetRequested;
using PasskeyTabHelper::WebAuthenticationIOSContentAreaEvent::kGetResolvedGpm;
using PasskeyTabHelper::WebAuthenticationIOSContentAreaEvent::
    kGetResolvedNonGpm;
using PasskeyTabHelper::WebAuthenticationIOSContentAreaEvent::
    kIncognitoInterstitialShown;
using PasskeyTabHelper::WebAuthenticationIOSContentAreaEvent::
    kSignalUnknownCredentialRequested;

namespace {

constexpr char kCredentialId[] = "credential_id";
constexpr char kCredentialId2[] = "credential_id_2";
constexpr char kUsername[] = "user@example.com";
constexpr char16_t kUsername16[] = u"user@example.com";
constexpr char kUserDisplayName[] = "User";
constexpr char kWellKnownURL[] = "https://example.com/.well-known/webauthn";
constexpr char kOriginURL[] = "https://example.com";
constexpr char kInsecureOriginURL[] = "http://example.com";
constexpr char kRelatedOriginURL[] = "https://example.ca";
constexpr char kSubdomainOriginURL[] = "https://sub.example.com";
constexpr char16_t kDeferToRendererJsCall[] = u"deferToRenderer";
constexpr char16_t kResolveAssertionRequestJsCall[] =
    u"resolveAssertionRequest";
constexpr char16_t kResolveAttestationRequestJsCall[] =
    u"resolveAttestationRequest";

constexpr char kWebAuthenticationIOSContentAreaEventHistogram[] =
    "WebAuthentication.IOS.ContentAreaEvent";
constexpr char kWebAuthenticationIOSContentAreaEventModalHistogram[] =
    "WebAuthentication.IOS.ContentAreaEvent.Modal";
constexpr char kWebAuthenticationIOSContentAreaEventConditionalHistogram[] =
    "WebAuthentication.IOS.ContentAreaEvent.Conditional";

constexpr char kMainRemoteFrameId[] = "1effd8f52a067c8d3a01762d3c41dfda";
constexpr char kChildRemoteFrameId[] = "2effd8f52a067c8d3a01762d3c41dfdb";
constexpr char kCrossOriginChildUrl[] = "https://victim.example";

constexpr int32_t kDeviceAuthorizationKeyVersion = 1;
constexpr int32_t kOtherDeviceAuthorizationKeyVersion = 2;
constexpr std::string_view kDeviceAuthorizationKey =
    "device_authorization_key_0123456";

// A `security_domain_encrypted` value with a P-256 private key, encrypted with
// a zeroed 32-byte trusted vault key and `kDeviceAuthorizationKey`.
constexpr auto kSecurityDomainEncrypted = base::span_from_cstring(
    "\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x20\x3d\x25\xa3"
    "\x1c\x98\xe9\x38\x26\xd4\x6f\x9a\xe8\x99\xcd\x89\x52\x50\x90\x53"
    "\xe3\xe4\x59\x7c\x35\xb7\xff\x01\x9a\xc7\x0e\xfa\xc1\xb7\xa1\x65"
    "\x67\x21\x74\x76\x0b\x3c\xa4\x0c\x25\x61\xf9\xed\x9c\x96\xe4\x82"
    "\x43\x5c\xe1\xe2\x35\xcf\x0e\xd1\x20\x85\x48\x93\xcf\x82\xc4\xcd"
    "\x0c\xd8\x46\xa3\xd8\xe8\x34\xfc\xfa\xf5\x24\xc2\x2b\x6a\x88\xe5"
    "\x58\xae\xa0\xfb\x65\xf6\x8c\x50\xc8\xe6\xda\xb2\x43\x86\xb5\x34"
    "\xaa\xb6\xd2\xd2\x8e\x2d\x02\x9b\xd6\x27\x59\x93\xb3\xc5\xa4");

AssertionRequestParams BuildTestAssertionRequestParams(
    const std::vector<device::PublicKeyCredentialDescriptor>& allow_credentials,
    device::UserVerificationRequirement user_verification =
        device::UserVerificationRequirement::kPreferred,
    std::string request_id = kFakeRequestId,
    std::string frame_id = web::kMainFakeFrameId,
    std::optional<std::string> remote_frame_token = std::nullopt,
    PasskeyRequestParams::RequestType request_type =
        PasskeyRequestParams::RequestType::kModal) {
  std::optional<autofill::RemoteFrameToken> remote_token;
  if (remote_frame_token && !remote_frame_token->empty()) {
    std::optional<base::UnguessableToken> deserialized =
        autofill::DeserializeJavaScriptFrameId(*remote_frame_token);
    if (deserialized) {
      remote_token = autofill::RemoteFrameToken(*deserialized);
    }
  }

  IOSPasskeyClient::RequestInfo request_info(frame_id, request_id,
                                             remote_token);
  device::PublicKeyCredentialRpEntity rp_entity(kRpId);
  std::vector<uint8_t> challenge;
  PasskeyExtensionData extension_data;
  PasskeyRequestParams request_params(
      std::move(request_info), std::move(rp_entity), std::move(challenge),
      user_verification, request_type, std::move(extension_data));
  return AssertionRequestParams(std::move(request_params), allow_credentials);
}

// Returns a passkey with `kCredentialId` whose secrets are in
// `kSecurityDomainEncrypted`.
sync_pb::WebauthnCredentialSpecifics CreateSecurityDomainEncryptedPasskey() {
  sync_pb::WebauthnCredentialSpecifics passkey = GetTestPasskey(kCredentialId);
  passkey.set_security_domain_encrypted(
      base::as_string_view(kSecurityDomainEncrypted));
  passkey.set_device_authorization_key_version(kDeviceAuthorizationKeyVersion);
  return passkey;
}

// Returns a successful fetch result with `kDeviceAuthorizationKey` as the key
// with `version`.
DeviceAuthFetchResult CreateDeviceAuthFetchResult(int32_t version) {
  DeviceAuthorizationKeys keys;
  DeviceAuthorizationKey* key = keys.add_keys();
  key->set_version(version);
  key->set_key(kDeviceAuthorizationKey);
  return DeviceAuthFetchResult{std::move(keys)};
}
}  // namespace

class PasskeyTabHelperTest : public PlatformTest {
 public:
  PasskeyTabHelperTest()
      : scoped_web_client_(std::make_unique<web::FakeWebClient>()) {
    static_cast<web::FakeWebClient*>(scoped_web_client_.Get())
        ->SetJavaScriptFeatures(
            {PasskeyJavaScriptFeature::GetInstance(),
             autofill::AutofillJavaScriptFeature::GetInstance()});
    fake_web_state_.SetBrowserState(&fake_browser_state_);
    fake_browser_state_.SetSharedURLLoaderFactory(
        base::MakeRefCounted<network::WeakWrapperSharedURLLoaderFactory>(
            &test_url_loader_factory_));
    web::test::OverrideJavaScriptFeatures(
        &fake_browser_state_,
        {PasskeyJavaScriptFeature::GetInstance(),
         autofill::AutofillJavaScriptFeature::GetInstance()});

    test_password_store_ =
        base::MakeRefCounted<password_manager::TestPasswordStore>();
    test_password_store_->Init();
    auto client = std::make_unique<FakeIOSPasskeyClient>();
    client_ = client.get();
    SetUpNavigationStateForWebState(&fake_web_state_, GURL(kOriginURL));
    PasskeyTabHelper::CreateForWebState(&fake_web_state_, passkey_model_.get(),
                                        test_password_store_,
                                        std::move(client));
    PasskeyChangeQuotaTracker::GetInstance()->ResetForTesting();
  }

  ~PasskeyTabHelperTest() override {
    if (test_password_store_) {
      test_password_store_->ShutdownOnUIThread();
    }
    client_ = nullptr;
  }

 protected:
  void SetUpChildFrameRegistrarAndRegisterFrame(
      const std::string& local_frame_id,
      const std::string& remote_frame_id) {
    autofill::ChildFrameRegistrar::GetOrCreateForWebState(&fake_web_state_);
    RegisterFrame(local_frame_id, remote_frame_id);
  }

  void RegisterFrame(const std::string& local_frame_id,
                     const std::string& remote_frame_id) {
    autofill::LocalFrameToken local_token(
        *autofill::DeserializeJavaScriptFrameId(local_frame_id));
    autofill::RemoteFrameToken remote_token(
        *autofill::DeserializeJavaScriptFrameId(remote_frame_id));
    autofill::ChildFrameRegistrar::FromWebState(&fake_web_state_)
        ->RegisterMapping(remote_token, local_token);
  }

  PasskeyTabHelper* passkey_tab_helper() {
    return PasskeyTabHelper::FromWebState(&fake_web_state_);
  }

  sync_pb::WebauthnCredentialSpecifics GetPasskey(const std::string& cred_id) {
    return *passkey_model_->GetPasskey(
        kRpId, cred_id, PasskeyModel::ShadowedCredentials::kInclude);
  }

  // Creates and adds a valid passkey to the model with an encrypted EC private
  // key, suitable for testing cryptographic assertions.
  sync_pb::WebauthnCredentialSpecifics AddValidPasskey(
      std::string_view rp_id = kRpId,
      const trusted_vault::TrustedVaultKeyAndVersion& trusted_vault_key =
          trusted_vault::TrustedVaultKeyAndVersion(std::vector<uint8_t>(32u, 0),
                                                   /*version=*/0)) {
    auto [specifics, public_key_spki_der] =
        passkey_model_utils::GeneratePasskeyAndEncryptSecrets(
            rp_id, {{1, 2, 3}, "test_user", "Test User"}, trusted_vault_key,
            /*device_authorization_key=*/std::nullopt,
            /*extension_input_data=*/{}, /*extension_output_data=*/nullptr,
            device::CoseAlgorithmIdentifier::kEs256);
    passkey_model_->CreatePasskey(specifics);
    return specifics;
  }

  void MaybeShowInterstitialAndRegister(RegistrationRequestParams params) {
    passkey_tab_helper()->MaybeShowInterstitialAndRegister(std::move(params));
  }

  void SetCertError(net::CertStatus cert_status) {
    web::NavigationItem* item =
        fake_web_state_.GetNavigationManager()->GetVisibleItem();
    CHECK(item);
    item->GetSSL().cert_status = cert_status;
    item->GetSSL().security_style = web::SECURITY_STYLE_AUTHENTICATION_BROKEN;
  }

  bool HasExcludedPasskey(const RegistrationRequestParams& params) {
    return passkey_tab_helper()->HasExcludedPasskey(params);
  }

  bool CanPerformAutomaticPasskeyUpgrade(
      const RegistrationRequestParams& params,
      const std::vector<password_manager::PasswordForm>& logins) {
    return passkey_tab_helper()->CanPerformAutomaticPasskeyUpgrade(
        params, password_manager::FromPasswordForms(logins));
  }

  // Returns the list of passkeys filtered by the allowed credentials list.
  std::vector<sync_pb::WebauthnCredentialSpecifics> GetFilteredPasskeys(
      const AssertionRequestParams& params) {
    return passkey_tab_helper()->GetFilteredPasskeys(params);
  }

  // Sets up a web frame manager with a web frame.
  void SetUpWebFramesManagerAndWebFrame(const GURL& origin) {
    SetUpNavigationStateForWebState(&fake_web_state_, origin);
    web::ContentWorld passkey_world =
        PasskeyJavaScriptFeature::GetInstance()->GetSupportedContentWorld();
    auto frames_manager = std::make_unique<web::FakeWebFramesManager>();
    auto frame = web::FakeWebFrame::CreateMainWebFrame(origin);
    frame->set_browser_state(&fake_browser_state_);
    frames_manager->AddWebFrame(std::move(frame));
    fake_web_state_.SetWebFramesManager(passkey_world,
                                        std::move(frames_manager));

    // Also set up a manager for AutofillJavaScriptFeature if it uses a
    // different world.
    web::ContentWorld autofill_world =
        autofill::AutofillJavaScriptFeature::GetInstance()
            ->GetSupportedContentWorld();
    if (passkey_world != autofill_world) {
      auto autofill_frames_manager =
          std::make_unique<web::FakeWebFramesManager>();
      auto autofill_frame = web::FakeWebFrame::CreateMainWebFrame(origin);
      autofill_frame->set_browser_state(&fake_browser_state_);
      autofill_frames_manager->AddWebFrame(std::move(autofill_frame));
      fake_web_state_.SetWebFramesManager(autofill_world,
                                          std::move(autofill_frames_manager));
    }
  }

  // Sets up a web frame manager without any web frames, and returns the
  // manager.
  web::FakeWebFramesManager* SetUpWebFramesManagerWithoutFrame() {
    web::ContentWorld passkey_world =
        PasskeyJavaScriptFeature::GetInstance()->GetSupportedContentWorld();
    auto frames_manager = std::make_unique<web::FakeWebFramesManager>();
    web::FakeWebFramesManager* frames_manager_ptr = frames_manager.get();
    fake_web_state_.SetWebFramesManager(passkey_world,
                                        std::move(frames_manager));

    web::ContentWorld autofill_world =
        autofill::AutofillJavaScriptFeature::GetInstance()
            ->GetSupportedContentWorld();
    if (passkey_world != autofill_world) {
      fake_web_state_.SetWebFramesManager(
          autofill_world, std::make_unique<web::FakeWebFramesManager>());
    }

    // Manually register the tab helper as observer to the frames manager.
    frames_manager_ptr->AddObserver(passkey_tab_helper());
    return frames_manager_ptr;
  }

  // Sets up the IOSPasswordManagerDriver needed to retrieve the
  // WebAuthnCredentialsDelegate.
  void SetUpIOSPasswordManagerDriver() {
    IOSPasswordManagerDriverFactory::CreateForWebState(
        &fake_web_state_, OCMStrictClassMock([SharedPasswordController class]),
        &password_manager_);
  }

  void SetUpRelatedOrigin() {
    SetUpIOSPasswordManagerDriver();
    SetUpWebFramesManagerAndWebFrame(GURL(kRelatedOriginURL));
  }

  // Sets up mock response for .well-known/webauthn with provided parameters.
  void SetUpMockWellKnownResponse(const std::string& body,
                                  const std::string& content_type,
                                  const std::string& mime_type,
                                  net::Error net_error) {
    network::mojom::URLResponseHeadPtr head =
        network::mojom::URLResponseHead::New();
    head->headers = base::MakeRefCounted<net::HttpResponseHeaders>("");
    head->headers->SetHeader("Content-Type", content_type);
    head->mime_type = mime_type;
    test_url_loader_factory_.AddResponse(
        GURL(kWellKnownURL), std::move(head), body,
        network::URLLoaderCompletionStatus(net_error));
  }

  // Returns a random request ID of the same charset as the fake request ID.
  std::string GetUniqueRequestId() {
    return base::HexEncodeLower(base::RandBytesAsVector(16));
  }

  // Verifies that ShouldPerformUserVerification returns the expected results
  // with and without biometric authentication enabled.
  void VerifyShouldPerformUserVerification(const std::string& request_id,
                                           bool expected_with_biometrics,
                                           bool expected_without_biometrics) {
    SCOPED_TRACE(testing::Message() << "ID: " << request_id);
    client_->SetBiometricsEnabled(true);
    EXPECT_EQ(passkey_tab_helper()->ShouldPerformUserVerification(request_id),
              std::optional<bool>(expected_with_biometrics));
    client_->SetBiometricsEnabled(false);
    EXPECT_EQ(passkey_tab_helper()->ShouldPerformUserVerification(request_id),
              std::optional<bool>(expected_without_biometrics));
  }

  // Handles a create request from the main frame, then starts the creation.
  void HandleCreateRequestAndStartCreation() {
    SetUpWebFramesManagerAndWebFrame(GURL(kOriginURL));
    SetUpIOSPasswordManagerDriver();
    passkey_tab_helper()->HandleCreateRequestedEvent(
        BuildRegistrationRequestParams({}));
    passkey_tab_helper()->StartPasskeyCreation(kFakeRequestId,
                                               /*did_complete_uv=*/false);
  }

  // Handles a get request from the main frame, then starts the assertion with
  // the passkey with `credential_id`.
  void HandleGetRequestAndStartAssertion(const std::string& credential_id) {
    SetUpWebFramesManagerAndWebFrame(GURL(kOriginURL));
    SetUpIOSPasswordManagerDriver();
    SetUpChildFrameRegistrarAndRegisterFrame(web::kMainFakeFrameId,
                                             kMainRemoteFrameId);
    passkey_tab_helper()->HandleGetRequestedEvent(
        BuildTestAssertionRequestParams(
            /*allow_credentials=*/{},
            device::UserVerificationRequirement::kPreferred, kFakeRequestId,
            web::kMainFakeFrameId, kMainRemoteFrameId));
    passkey_tab_helper()->StartPasskeyAssertion(kFakeRequestId, credential_id,
                                                /*did_complete_uv=*/false);
  }

  // Delivers a script message directly to PasskeyJavaScriptFeature.
  void DispatchScriptMessage(base::DictValue body,
                             const GURL& origin_url = GURL(kOriginURL),
                             bool is_user_interacting = true) {
    auto body_value = std::make_unique<base::Value>(std::move(body));
    web::ScriptMessage message(std::move(body_value), is_user_interacting,
                               /*is_main_frame=*/true, origin_url,
                               url::Origin::Create(origin_url));
    PasskeyJavaScriptFeature::GetInstance()->ScriptMessageReceived(
        &fake_web_state_, message);
  }

  // Returns the last JavaScript call made in the main frame.
  std::u16string GetLastJavaScriptCall() {
    web::FakeWebFramesManager* frames_manager =
        static_cast<web::FakeWebFramesManager*>(
            fake_web_state_.GetWebFramesManager(
                PasskeyJavaScriptFeature::GetInstance()
                    ->GetSupportedContentWorld()));
    return static_cast<web::FakeWebFrame*>(
               frames_manager->GetFrameWithId(web::kMainFakeFrameId))
        ->GetLastJavaScriptCall();
  }

  web::WebTaskEnvironment task_environment_{
      web::WebTaskEnvironment::TimeSource::MOCK_TIME};
  web::ScopedTestingWebClient scoped_web_client_;
  base::HistogramTester histogram_tester_;
  std::unique_ptr<PasskeyModel> passkey_model_ =
      std::make_unique<TestPasskeyModel>();
  web::FakeBrowserState fake_browser_state_;
  network::TestURLLoaderFactory test_url_loader_factory_;
  raw_ptr<FakeIOSPasskeyClient> client_ = nullptr;
  password_manager::MockPasswordManager password_manager_;
  scoped_refptr<password_manager::TestPasswordStore> test_password_store_;
  web::FakeWebState fake_web_state_;
};

TEST_F(PasskeyTabHelperTest, LogsEventFromGetRequested) {
  passkey_tab_helper()->LogEvent(kGetRequested);

  constexpr int kGetRequestedBucket = 0;
  histogram_tester_.ExpectUniqueSample(
      kWebAuthenticationIOSContentAreaEventHistogram, kGetRequestedBucket,
      /*count=*/1);
}

TEST_F(PasskeyTabHelperTest, LogsEventFromCreateRequested) {
  passkey_tab_helper()->LogEvent(kCreateRequested);

  constexpr int kCreateRequestedBucket = 1;
  histogram_tester_.ExpectUniqueSample(
      kWebAuthenticationIOSContentAreaEventHistogram, kCreateRequestedBucket,
      /*count=*/1);
}

TEST_F(PasskeyTabHelperTest, LogsGetResolvedEventGpmPasskey) {
  passkey_tab_helper()->LogEvent(kGetResolvedGpm);

  constexpr int kGetResolvedGpmBucket = 2;
  histogram_tester_.ExpectUniqueSample(
      kWebAuthenticationIOSContentAreaEventHistogram, kGetResolvedGpmBucket,
      /*count=*/1);
}

TEST_F(PasskeyTabHelperTest, LogsGetResolvedEventNonGpmPasskey) {
  passkey_tab_helper()->LogEvent(kGetResolvedNonGpm);

  constexpr int kGetResolvedNonGpmBucket = 3;
  histogram_tester_.ExpectUniqueSample(
      kWebAuthenticationIOSContentAreaEventHistogram, kGetResolvedNonGpmBucket,
      /*count=*/1);
}

TEST_F(PasskeyTabHelperTest, LogsEventFromCreateResolvedGpm) {
  passkey_tab_helper()->LogEvent(kCreateResolvedGpm);

  constexpr int kCreateRequestedBucket = 4;
  histogram_tester_.ExpectUniqueSample(
      kWebAuthenticationIOSContentAreaEventHistogram, kCreateRequestedBucket,
      /*count=*/1);
}

TEST_F(PasskeyTabHelperTest, LogsEventFromCreateResolvedNonGpm) {
  passkey_tab_helper()->LogEvent(kCreateResolvedNonGpm);

  constexpr int kCreateRequestedBucket = 5;
  histogram_tester_.ExpectUniqueSample(
      kWebAuthenticationIOSContentAreaEventHistogram, kCreateRequestedBucket,
      /*count=*/1);
}

TEST_F(PasskeyTabHelperTest, LogsEventWithMediationVariants) {
  passkey_tab_helper()->LogEvent(kGetRequested,
                                 PasskeyRequestMediation::kModal);
  passkey_tab_helper()->LogEvent(kCreateRequested,
                                 PasskeyRequestMediation::kConditional);
  passkey_tab_helper()->LogEvent(kSignalUnknownCredentialRequested,
                                 std::nullopt);

  histogram_tester_.ExpectBucketCount(
      kWebAuthenticationIOSContentAreaEventHistogram,
      static_cast<int>(kGetRequested), 1);
  histogram_tester_.ExpectBucketCount(
      kWebAuthenticationIOSContentAreaEventHistogram,
      static_cast<int>(kCreateRequested), 1);
  histogram_tester_.ExpectBucketCount(
      kWebAuthenticationIOSContentAreaEventHistogram,
      static_cast<int>(kSignalUnknownCredentialRequested), 1);
  histogram_tester_.ExpectTotalCount(
      kWebAuthenticationIOSContentAreaEventHistogram, 3);

  histogram_tester_.ExpectUniqueSample(
      kWebAuthenticationIOSContentAreaEventModalHistogram,
      static_cast<int>(kGetRequested), 1);
  histogram_tester_.ExpectUniqueSample(
      kWebAuthenticationIOSContentAreaEventConditionalHistogram,
      static_cast<int>(kCreateRequested), 1);
}

TEST_F(PasskeyTabHelperTest, HasExcludedPasskey) {
  // Empty exclude credentials list, expecting no match.
  std::vector<device::PublicKeyCredentialDescriptor> exclude_credentials;
  ASSERT_FALSE(
      HasExcludedPasskey(BuildRegistrationRequestParams(exclude_credentials)));

  // Add passkey with kCredentialId.
  sync_pb::WebauthnCredentialSpecifics passkey = GetTestPasskey(kCredentialId);
  passkey_model_->AddNewPasskeyForTesting(std::move(passkey));

  // Add kCredentialId2 to exclude credentials list, expecting no match.
  exclude_credentials.push_back(
      {device::CredentialType::kPublicKey, AsByteVector(kCredentialId2)});
  ASSERT_FALSE(
      HasExcludedPasskey(BuildRegistrationRequestParams(exclude_credentials)));

  // Add kCredentialId to exclude credentials list, expecting a match.
  exclude_credentials.push_back(
      {device::CredentialType::kPublicKey, AsByteVector(kCredentialId)});
  ASSERT_TRUE(
      HasExcludedPasskey(BuildRegistrationRequestParams(exclude_credentials)));
}

TEST_F(PasskeyTabHelperTest, FilterPasskeys) {
  // Add passkey with kCredentialId.
  sync_pb::WebauthnCredentialSpecifics passkey = GetTestPasskey(kCredentialId);
  passkey_model_->AddNewPasskeyForTesting(std::move(passkey));

  // Add passkey with kCredentialId2.
  sync_pb::WebauthnCredentialSpecifics passkey2 =
      GetTestPasskey(kCredentialId2);
  passkey_model_->AddNewPasskeyForTesting(std::move(passkey2));

  // Make sure 2 distinct passkeys were added.
  std::vector<sync_pb::WebauthnCredentialSpecifics> passkeys =
      passkey_model_->GetPasskeys(kRpId,
                                  PasskeyModel::ShadowedCredentials::kExclude);
  EXPECT_EQ(passkeys.size(), 2u);

  // Empty allow credentials list, expect no filtering.
  std::vector<device::PublicKeyCredentialDescriptor> allow_credentials;
  std::vector<sync_pb::WebauthnCredentialSpecifics> filtered_passkeys =
      GetFilteredPasskeys(BuildAssertionRequestParams(allow_credentials));
  EXPECT_EQ(filtered_passkeys.size(), 2u);

  // Add kCredentialId2 to allow credentials list, expect 1 filtered passkey.
  allow_credentials.push_back(
      {device::CredentialType::kPublicKey, AsByteVector(kCredentialId2)});
  filtered_passkeys =
      GetFilteredPasskeys(BuildAssertionRequestParams(allow_credentials));
  EXPECT_EQ(filtered_passkeys.size(), 1u);

  // Add kCredentialId to allow credentials list, expect 1 filtered passkey.
  allow_credentials.clear();
  allow_credentials.push_back(
      {device::CredentialType::kPublicKey, AsByteVector(kCredentialId)});
  filtered_passkeys =
      GetFilteredPasskeys(BuildAssertionRequestParams(allow_credentials));
  EXPECT_EQ(filtered_passkeys.size(), 1u);

  // Have both credentials in the allow credentials list, expect no filtering.
  allow_credentials.push_back(
      {device::CredentialType::kPublicKey, AsByteVector(kCredentialId2)});
  filtered_passkeys =
      GetFilteredPasskeys(BuildAssertionRequestParams(allow_credentials));
  EXPECT_EQ(filtered_passkeys.size(), 2u);
}

// Tests that `HasCredential` ignores hidden passkeys.
TEST_F(PasskeyTabHelperTest, HasCredentialIgnoresHiddenPasskey) {
  sync_pb::WebauthnCredentialSpecifics passkey = GetTestPasskey(kCredentialId);
  passkey_model_->AddNewPasskeyForTesting(std::move(passkey));
  EXPECT_TRUE(passkey_tab_helper()->HasCredential(kRpId, kCredentialId));

  static_cast<TestPasskeyModel*>(passkey_model_.get())
      ->HidePasskey(kCredentialId, base::Time::Now());
  EXPECT_FALSE(passkey_tab_helper()->HasCredential(kRpId, kCredentialId));
}

// Tests that `HasExcludedPasskey` ignores hidden passkeys.
TEST_F(PasskeyTabHelperTest, HasExcludedPasskeyIgnoresHiddenPasskey) {
  sync_pb::WebauthnCredentialSpecifics passkey = GetTestPasskey(kCredentialId);
  passkey_model_->AddNewPasskeyForTesting(std::move(passkey));
  static_cast<TestPasskeyModel*>(passkey_model_.get())
      ->HidePasskey(kCredentialId, base::Time::Now());

  std::vector<device::PublicKeyCredentialDescriptor> exclude_credentials = {
      {device::CredentialType::kPublicKey, AsByteVector(kCredentialId)}};
  EXPECT_FALSE(
      HasExcludedPasskey(BuildRegistrationRequestParams(exclude_credentials)));
}

// Tests that `GetFilteredPasskeys` excludes hidden credentials both when
// `allow_credentials` is empty and when it explicitly includes the hidden
// credential ID.
TEST_F(PasskeyTabHelperTest, FilterPasskeysExcludesHiddenCredentials) {
  passkey_model_->AddNewPasskeyForTesting(GetTestPasskey(kCredentialId));
  passkey_model_->AddNewPasskeyForTesting(GetTestPasskey(kCredentialId2));
  static_cast<TestPasskeyModel*>(passkey_model_.get())
      ->HidePasskey(kCredentialId, base::Time::Now());

  std::vector<sync_pb::WebauthnCredentialSpecifics> filtered_passkeys =
      GetFilteredPasskeys(
          BuildAssertionRequestParams(/*allow_credentials=*/{}));
  ASSERT_EQ(filtered_passkeys.size(), 1u);
  EXPECT_EQ(filtered_passkeys[0].credential_id(), kCredentialId2);

  std::vector<device::PublicKeyCredentialDescriptor> allow_hidden = {
      {device::CredentialType::kPublicKey, AsByteVector(kCredentialId)}};
  EXPECT_TRUE(
      GetFilteredPasskeys(BuildAssertionRequestParams(allow_hidden)).empty());
}

// Tests that the IOSWebAuthnCredentialsDelegate receives the available passkeys
// when a passkey assertion request is processed.
TEST_F(PasskeyTabHelperTest, SendPasskeysToWebAuthnCredentialsDelegate) {
  SetUpWebFramesManagerAndWebFrame(GURL(kOriginURL));
  SetUpIOSPasswordManagerDriver();
  SetUpChildFrameRegistrarAndRegisterFrame(web::kMainFakeFrameId,
                                           kMainRemoteFrameId);

  // Add passkey with `kCredentialId`.
  sync_pb::WebauthnCredentialSpecifics passkey = GetTestPasskey(kCredentialId);
  passkey_model_->AddNewPasskeyForTesting(std::move(passkey));

  IOSWebAuthnCredentialsDelegate* delegate =
      IOSWebAuthnCredentialsDelegateFactory::GetFactory(&fake_web_state_)
          ->GetDelegateForFrameId(web::kMainFakeFrameId);

  // Verify that the delegate has no passkeys initially.
  auto passkeys_before = delegate->GetPasskeys();
  ASSERT_FALSE(passkeys_before.has_value());
  EXPECT_EQ(passkeys_before.error(),
            password_manager::WebAuthnCredentialsDelegate::
                PasskeysUnavailableReason::kNotReceived);

  AssertionRequestParams params = BuildTestAssertionRequestParams(
      /*allow_credentials=*/{}, device::UserVerificationRequirement::kPreferred,
      kFakeRequestId, web::kMainFakeFrameId, kMainRemoteFrameId);
  passkey_tab_helper()->HandleGetRequestedEvent(std::move(params));

  // Verify that the delegate has received the passkey.
  auto passkeys_after = delegate->GetPasskeys();
  ASSERT_TRUE(passkeys_after.has_value());
  EXPECT_EQ(passkeys_after.value()->size(), 1u);
  EXPECT_EQ(passkeys_after.value()->at(0).credential_id(),
            AsByteVector(kCredentialId));
}

// Tests that marking a passkey as user verified is correctly reflected when the
// passkey is selected via the delegate.
TEST_F(PasskeyTabHelperTest, MarkPasskeyAsUserVerified) {
  SetUpWebFramesManagerAndWebFrame(GURL(kOriginURL));
  SetUpIOSPasswordManagerDriver();
  SetUpChildFrameRegistrarAndRegisterFrame(web::kMainFakeFrameId,
                                           kMainRemoteFrameId);

  // Add passkey with `kCredentialId`.
  sync_pb::WebauthnCredentialSpecifics passkey = GetTestPasskey(kCredentialId);
  passkey_model_->AddNewPasskeyForTesting(std::move(passkey));

  IOSWebAuthnCredentialsDelegate* delegate =
      IOSWebAuthnCredentialsDelegateFactory::GetFactory(&fake_web_state_)
          ->GetDelegateForFrameId(web::kMainFakeFrameId);

  AssertionRequestParams params = BuildTestAssertionRequestParams(
      /*allow_credentials=*/{}, device::UserVerificationRequirement::kPreferred,
      kFakeRequestId, web::kMainFakeFrameId, kMainRemoteFrameId);
  passkey_tab_helper()->HandleGetRequestedEvent(std::move(params));

  // Verify that the delegate has received the passkey.
  auto passkeys = delegate->GetPasskeys();
  ASSERT_TRUE(passkeys.has_value());
  ASSERT_EQ(passkeys.value()->size(), 1u);

  // Base64 encode the credential ID to use as backend_id.
  std::string backend_id = base::Base64Encode(kCredentialId);

  // Mark the passkey as user verified.
  delegate->MarkPasskeyAsUserVerified(backend_id);

  // Select the passkey.
  base::RunLoop run_loop;
  delegate->SelectPasskey(backend_id, run_loop.QuitClosure());
  run_loop.Run();

  // The last verification status should now be kCompleted.
  EXPECT_EQ(client_->last_user_verification_status(),
            PasskeyUserVerificationStatus::kCompleted);
}

// Tests that duplicate passkey selection attempts are ignored and do not
// trigger multiple assertions.
TEST_F(PasskeyTabHelperTest, DuplicateSelectPasskeyIgnored) {
  SetUpWebFramesManagerAndWebFrame(GURL(kOriginURL));
  SetUpIOSPasswordManagerDriver();
  SetUpChildFrameRegistrarAndRegisterFrame(web::kMainFakeFrameId,
                                           kMainRemoteFrameId);

  // Add passkey with `kCredentialId`.
  sync_pb::WebauthnCredentialSpecifics passkey = GetTestPasskey(kCredentialId);
  passkey_model_->AddNewPasskeyForTesting(std::move(passkey));

  IOSWebAuthnCredentialsDelegate* delegate =
      IOSWebAuthnCredentialsDelegateFactory::GetFactory(&fake_web_state_)
          ->GetDelegateForFrameId(web::kMainFakeFrameId);

  AssertionRequestParams params = BuildTestAssertionRequestParams(
      /*allow_credentials=*/{}, device::UserVerificationRequirement::kPreferred,
      kFakeRequestId, web::kMainFakeFrameId, kMainRemoteFrameId);
  passkey_tab_helper()->HandleGetRequestedEvent(std::move(params));

  // Verify that the delegate has received the passkey.
  auto passkeys = delegate->GetPasskeys();
  ASSERT_TRUE(passkeys.has_value());
  ASSERT_EQ(passkeys.value()->size(), 1u);
  EXPECT_FALSE(delegate->HasPendingPasskeySelection());

  // Base64 encode the credential ID to use as backend_id.
  std::string backend_id = base::Base64Encode(kCredentialId);

  // Select the passkey.
  base::test::TestFuture<void> future;
  delegate->SelectPasskey(backend_id, future.GetCallback());
  EXPECT_TRUE(future.Wait());
  EXPECT_TRUE(delegate->HasPendingPasskeySelection());

  // A second selection attempt should be ignored without running callback or
  // triggering DumpWithoutCrashing.
  base::test::TestFuture<void> second_future;
  delegate->SelectPasskey(backend_id, second_future.GetCallback());
  EXPECT_FALSE(second_future.IsReady());
  EXPECT_TRUE(delegate->HasPendingPasskeySelection());

  // Receiving new credentials resets the pending selection state.
  AssertionRequestParams params2 = BuildTestAssertionRequestParams(
      /*allow_credentials=*/{}, device::UserVerificationRequirement::kPreferred,
      "fake_request_id_2", web::kMainFakeFrameId, kMainRemoteFrameId);
  passkey_tab_helper()->HandleGetRequestedEvent(std::move(params2));
  EXPECT_FALSE(delegate->HasPendingPasskeySelection());
}

// Tests that example.ca can access passkeys using relying party id
// example.com when remote validation passes.
TEST_F(PasskeyTabHelperTest, RequestPasskeyFromRelatedOriginSuccess) {
  SetUpRelatedOrigin();
  SetUpChildFrameRegistrarAndRegisterFrame(web::kMainFakeFrameId,
                                           kMainRemoteFrameId);

  SetUpMockWellKnownResponse(R"({ "origins": ["https://example.ca"] })",
                             "application/json", "application/json", net::OK);

  passkey_tab_helper()->HandleGetRequestedEvent(BuildTestAssertionRequestParams(
      {}, device::UserVerificationRequirement::kPreferred, kFakeRequestId,
      web::kMainFakeFrameId, kMainRemoteFrameId));

  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return client_->DidShowSuggestionBottomSheet(); }));
}

// Tests that example.ca can not access passkeys using relying party id
// example.com when remote validation fails.
TEST_F(PasskeyTabHelperTest, RequestPasskeyFromRelatedOriginFailure) {
  SetUpRelatedOrigin();
  SetUpChildFrameRegistrarAndRegisterFrame(web::kMainFakeFrameId,
                                           kMainRemoteFrameId);

  SetUpMockWellKnownResponse(R"({ "origins": ["https://example.uk"] })",
                             "application/json", "application/json", net::OK);

  passkey_tab_helper()->HandleGetRequestedEvent(BuildTestAssertionRequestParams(
      {}, device::UserVerificationRequirement::kPreferred, kFakeRequestId,
      web::kMainFakeFrameId, kMainRemoteFrameId));

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return !passkey_tab_helper()->HasPendingValidationForTesting();
  }));

  EXPECT_FALSE(client_->DidShowSuggestionBottomSheet());
}

// Tests that example.ca can register a passkey using relying party id
// example.com when remote validation passes.
TEST_F(PasskeyTabHelperTest, CreatePasskeyFromRelatedOriginSuccess) {
  SetUpRelatedOrigin();

  SetUpMockWellKnownResponse(R"({ "origins": ["https://example.ca"] })",
                             "application/json", "application/json", net::OK);

  passkey_tab_helper()->HandleCreateRequestedEvent(
      BuildRegistrationRequestParams({}));

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return !passkey_tab_helper()->HasPendingValidationForTesting();
  }));

  EXPECT_TRUE(client_->DidShowCreationBottomSheet());
}

// Tests that example.ca can not register a passkey using relying party id
// example.com when remote validation fails.
TEST_F(PasskeyTabHelperTest, CreatePasskeyFromRelatedOriginFailure) {
  SetUpRelatedOrigin();

  SetUpMockWellKnownResponse(R"({ "origins": ["https://example.uk"] })",
                             "application/json", "application/json", net::OK);

  passkey_tab_helper()->HandleCreateRequestedEvent(
      BuildRegistrationRequestParams({}));

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return !passkey_tab_helper()->HasPendingValidationForTesting();
  }));

  EXPECT_FALSE(client_->DidShowCreationBottomSheet());
}

// Tests that ShouldPerformUserVerification returns the correct value for
// assertion and registration requests.
TEST_F(PasskeyTabHelperTest, ShouldPerformUserVerification) {
  SetUpWebFramesManagerAndWebFrame(GURL(kOriginURL));
  SetUpIOSPasswordManagerDriver();
  SetUpChildFrameRegistrarAndRegisterFrame(web::kMainFakeFrameId,
                                           kMainRemoteFrameId);

  // Test with non-existent request ID.
  EXPECT_EQ(passkey_tab_helper()->ShouldPerformUserVerification("non-existent"),
            std::nullopt);

  // An array of user verification requirements, and their expected values.
  struct UserVerificationRequirementTest {
    device::UserVerificationRequirement requirement;
    bool expected_with_biometrics;
    bool expected_without_biometrics;
  };

  std::vector<UserVerificationRequirementTest> user_verification_requirements =
      {{device::UserVerificationRequirement::kPreferred,
        /*expected_with_biometrics=*/true,
        /*expected_without_biometrics=*/false},
       {device::UserVerificationRequirement::kRequired,
        /*expected_with_biometrics=*/true,
        /*expected_without_biometrics=*/true},
       {device::UserVerificationRequirement::kDiscouraged,
        /*expected_with_biometrics=*/false,
        /*expected_without_biometrics=*/false}};

  // Tests assertion requests.
  for (const auto& test : user_verification_requirements) {
    std::string request_id = GetUniqueRequestId();
    passkey_tab_helper()->HandleGetRequestedEvent(
        BuildTestAssertionRequestParams({}, test.requirement, request_id,
                                        web::kMainFakeFrameId,
                                        kMainRemoteFrameId));
    VerifyShouldPerformUserVerification(request_id,
                                        test.expected_with_biometrics,
                                        test.expected_without_biometrics);
  }

  // Tests registration requests.
  for (const auto& test : user_verification_requirements) {
    std::string request_id = GetUniqueRequestId();
    passkey_tab_helper()->HandleCreateRequestedEvent(
        BuildRegistrationRequestParams({}, test.requirement, request_id));
    VerifyShouldPerformUserVerification(request_id,
                                        test.expected_with_biometrics,
                                        test.expected_without_biometrics);
  }
}

// Tests that conditional create requests never require user verification, even
// when biometric authentication is enabled and the RP requests `kRequired`.
TEST_F(PasskeyTabHelperTest, ConditionalCreateDoesNotPerformUserVerification) {
  for (device::UserVerificationRequirement requirement :
       {device::UserVerificationRequirement::kPreferred,
        device::UserVerificationRequirement::kRequired,
        device::UserVerificationRequirement::kDiscouraged}) {
    PasskeyRequestParams request_params(
        IOSPasskeyClient::RequestInfo(web::kMainFakeFrameId, kFakeRequestId),
        device::PublicKeyCredentialRpEntity(kRpId), /*challenge=*/{},
        requirement, PasskeyRequestParams::RequestType::kConditionalCreate,
        PasskeyExtensionData());
    RegistrationRequestParams params(
        std::move(request_params), device::PublicKeyCredentialUserEntity(),
        /*exclude_credentials=*/{}, device::CoseAlgorithmIdentifier::kEs256);
    EXPECT_FALSE(params.ShouldPerformUserVerification(
        /*is_biometric_authentication_enabled=*/true));
    EXPECT_FALSE(params.ShouldPerformUserVerification(
        /*is_biometric_authentication_enabled=*/false));
  }
}

TEST_F(PasskeyTabHelperTest, MaybeShowInterstitialAndRegisterAndContinue) {
  fake_browser_state_.SetOffTheRecord(true);
  SetUpWebFramesManagerAndWebFrame(GURL(kOriginURL));

  client_->SetInterstitialProceeds(true);
  MaybeShowInterstitialAndRegister(BuildRegistrationRequestParams({}));

  EXPECT_TRUE(client_->DidShowInterstitial());
  EXPECT_TRUE(client_->DidShowCreationBottomSheet());
  histogram_tester_.ExpectUniqueSample(
      kWebAuthenticationIOSContentAreaEventHistogram,
      static_cast<int>(kIncognitoInterstitialShown),
      /*count=*/1);
  histogram_tester_.ExpectUniqueSample(
      kWebAuthenticationIOSContentAreaEventModalHistogram,
      static_cast<int>(kIncognitoInterstitialShown),
      /*count=*/1);
  histogram_tester_.ExpectTotalCount(
      kWebAuthenticationIOSContentAreaEventConditionalHistogram, 0);
}

TEST_F(PasskeyTabHelperTest, MaybeShowInterstitialAndRegisterAndCancel) {
  fake_browser_state_.SetOffTheRecord(true);
  SetUpWebFramesManagerAndWebFrame(GURL(kOriginURL));

  client_->SetInterstitialProceeds(false);
  MaybeShowInterstitialAndRegister(BuildRegistrationRequestParams({}));

  EXPECT_TRUE(client_->DidShowInterstitial());
  EXPECT_FALSE(client_->DidShowCreationBottomSheet());
  histogram_tester_.ExpectUniqueSample(
      kWebAuthenticationIOSContentAreaEventHistogram,
      static_cast<int>(kIncognitoInterstitialShown),
      /*count=*/1);
  histogram_tester_.ExpectUniqueSample(
      kWebAuthenticationIOSContentAreaEventModalHistogram,
      static_cast<int>(kIncognitoInterstitialShown),
      /*count=*/1);
  histogram_tester_.ExpectTotalCount(
      kWebAuthenticationIOSContentAreaEventConditionalHistogram, 0);
}

TEST_F(PasskeyTabHelperTest, NoInterstitial) {
  fake_browser_state_.SetOffTheRecord(false);
  SetUpWebFramesManagerAndWebFrame(GURL(kOriginURL));

  MaybeShowInterstitialAndRegister(BuildRegistrationRequestParams({}));
  EXPECT_FALSE(client_->DidShowInterstitial());
  EXPECT_TRUE(client_->DidShowCreationBottomSheet());
}

// Tests that a modal create request in off-the-record mode shows the incognito
// interstitial end-to-end via HandleCreateRequestedEvent.
TEST_F(PasskeyTabHelperTest, ModalCreateOffTheRecordShowsInterstitialEndToEnd) {
  fake_browser_state_.SetOffTheRecord(true);
  SetUpWebFramesManagerAndWebFrame(GURL(kOriginURL));

  client_->SetInterstitialProceeds(true);
  passkey_tab_helper()->HandleCreateRequestedEvent(
      BuildRegistrationRequestParams({}));

  EXPECT_TRUE(client_->DidShowInterstitial());
  EXPECT_TRUE(client_->DidShowCreationBottomSheet());
  histogram_tester_.ExpectUniqueSample(
      kWebAuthenticationIOSContentAreaEventHistogram,
      static_cast<int>(kIncognitoInterstitialShown),
      /*count=*/1);
}

TEST_F(PasskeyTabHelperTest, HandleRegistrationDefersWhenGpmDisabled) {
  SetUpWebFramesManagerAndWebFrame(GURL(kOriginURL));
  SetUpIOSPasswordManagerDriver();

  client_->SetGpmPasskeySavingEnabled(false);

  passkey_tab_helper()->HandleCreateRequestedEvent(
      BuildRegistrationRequestParams({}));

  EXPECT_FALSE(client_->DidShowCreationBottomSheet());
  EXPECT_FALSE(client_->DidFetchTrustedVaultKeys());
}

// Tests that automatic passkey upgrade is allowed for a valid, recent login.
TEST_F(PasskeyTabHelperTest, AutomaticPasskeyUpgradeSuccess) {
  passkey_tab_helper()->RecordPasswordLogin(
      "", url::Origin::Create(GURL(kOriginURL)));

  password_manager::PasswordForm form;
  form.username_value = u"";
  form.url = GURL(kOriginURL);
  form.date_last_used = base::Time::Now();

  std::vector<password_manager::PasswordForm> results;
  results.push_back(form);

  RegistrationRequestParams params = BuildRegistrationRequestParams({});

  EXPECT_TRUE(CanPerformAutomaticPasskeyUpgrade(params, results));
}

// Tests that automatic passkey upgrade is denied if the login is too old.
TEST_F(PasskeyTabHelperTest, AutomaticPasskeyUpgradeThresholdEnforcement) {
  passkey_tab_helper()->RecordPasswordLogin(
      "", url::Origin::Create(GURL(kOriginURL)));

  password_manager::PasswordForm form;
  form.username_value = u"";
  form.url = GURL(kOriginURL);
  form.date_last_used = base::Time::Now() - base::Minutes(6);

  std::vector<password_manager::PasswordForm> results;
  results.push_back(form);

  RegistrationRequestParams params = BuildRegistrationRequestParams({});

  EXPECT_FALSE(CanPerformAutomaticPasskeyUpgrade(params, results));
}

// Tests that automatic passkey upgrade is denied if no logins are found.
TEST_F(PasskeyTabHelperTest, AutomaticPasskeyUpgradeRemovalHandling) {
  passkey_tab_helper()->RecordPasswordLogin(
      "", url::Origin::Create(GURL(kOriginURL)));

  password_manager::PasswordForm form;
  form.username_value = u"";
  form.url = GURL(kOriginURL);
  form.date_last_used = base::Time::Now();

  RegistrationRequestParams params = BuildRegistrationRequestParams({});

  std::vector<password_manager::PasswordForm> empty_results;
  EXPECT_FALSE(CanPerformAutomaticPasskeyUpgrade(params, empty_results));

  std::vector<password_manager::PasswordForm> results;
  results.push_back(form);
  EXPECT_TRUE(CanPerformAutomaticPasskeyUpgrade(params, results));
}

// Tests that automatic passkey upgrade allows matching subdomains via eTLD+1.
TEST_F(PasskeyTabHelperTest, AutomaticPasskeyUpgradeRpIdNormalization) {
  passkey_tab_helper()->RecordPasswordLogin(
      "", url::Origin::Create(GURL(kSubdomainOriginURL)));

  password_manager::PasswordForm form;
  form.username_value = u"";
  form.url = GURL(kSubdomainOriginURL);
  form.date_last_used = base::Time::Now();

  std::vector<password_manager::PasswordForm> results;
  results.push_back(form);

  RegistrationRequestParams params = BuildRegistrationRequestParams({});

  EXPECT_TRUE(CanPerformAutomaticPasskeyUpgrade(params, results));
}

// Tests that automatic passkey upgrade eligibility is single-use and consumed
// after a successful upgrade evaluation.
TEST_F(PasskeyTabHelperTest, AutomaticPasskeyUpgradeSingleUse) {
  passkey_tab_helper()->RecordPasswordLogin(
      "", url::Origin::Create(GURL(kOriginURL)));

  password_manager::PasswordForm form;
  form.username_value = u"";
  form.url = GURL(kOriginURL);
  form.date_last_used = base::Time::Now();

  std::vector<password_manager::PasswordForm> results;
  results.push_back(form);

  RegistrationRequestParams params = BuildRegistrationRequestParams({});

  EXPECT_TRUE(CanPerformAutomaticPasskeyUpgrade(params, results));
  // The second attempt must fail because the eligibility was consumed.
  EXPECT_FALSE(CanPerformAutomaticPasskeyUpgrade(params, results));
}

// Tests that automatic passkey upgrade is denied if the tab did not record a
// password login, even if matching credentials exist in the password store.
TEST_F(PasskeyTabHelperTest, AutomaticPasskeyUpgradeRequiresTabEligibility) {
  password_manager::PasswordForm form;
  form.username_value = u"";
  form.url = GURL(kOriginURL);
  form.date_last_used = base::Time::Now();

  std::vector<password_manager::PasswordForm> results;
  results.push_back(form);

  RegistrationRequestParams params = BuildRegistrationRequestParams({});

  EXPECT_FALSE(CanPerformAutomaticPasskeyUpgrade(params, results));
}

// Tests that automatic passkey upgrade tab eligibility expires after the
// recency threshold.
TEST_F(PasskeyTabHelperTest, AutomaticPasskeyUpgradeExpiredTabEligibility) {
  passkey_tab_helper()->RecordPasswordLogin(
      "", url::Origin::Create(GURL(kOriginURL)));
  task_environment_.FastForwardBy(base::Minutes(6));

  password_manager::PasswordForm form;
  form.username_value = u"";
  form.url = GURL(kOriginURL);
  form.date_last_used = base::Time::Now();

  std::vector<password_manager::PasswordForm> results;
  results.push_back(form);

  RegistrationRequestParams params = BuildRegistrationRequestParams({});

  EXPECT_FALSE(CanPerformAutomaticPasskeyUpgrade(params, results));
}

// Tests HasAutomaticPasskeyUpgradeEligibility directly under various
// conditions.
TEST_F(PasskeyTabHelperTest, HasAutomaticPasskeyUpgradeEligibility) {
  RegistrationRequestParams params = BuildRegistrationRequestParams({});

  // No login recorded -> not eligible.
  EXPECT_FALSE(
      passkey_tab_helper()->HasAutomaticPasskeyUpgradeEligibility(params));

  // Record login -> eligible.
  passkey_tab_helper()->RecordPasswordLogin(
      "", url::Origin::Create(GURL(kOriginURL)));
  EXPECT_TRUE(
      passkey_tab_helper()->HasAutomaticPasskeyUpgradeEligibility(params));

  // Forwarding past threshold -> expired.
  task_environment_.FastForwardBy(base::Minutes(6));
  EXPECT_FALSE(
      passkey_tab_helper()->HasAutomaticPasskeyUpgradeEligibility(params));
}

// Tests that recording a password login with an opaque origin does not
// establish automatic passkey upgrade eligibility.
TEST_F(PasskeyTabHelperTest, AutomaticPasskeyUpgradeOpaqueOriginDenied) {
  RegistrationRequestParams params = BuildRegistrationRequestParams({});

  passkey_tab_helper()->RecordPasswordLogin("", url::Origin());
  EXPECT_FALSE(
      passkey_tab_helper()->HasAutomaticPasskeyUpgradeEligibility(params));
}

// Tests that automatic passkey upgrade is denied when the pref is disabled on
// the client.
TEST_F(PasskeyTabHelperTest, AutomaticPasskeyUpgradePrefDisabled) {
  passkey_tab_helper()->RecordPasswordLogin(
      "", url::Origin::Create(GURL(kOriginURL)));

  password_manager::PasswordForm form;
  form.username_value = u"";
  form.url = GURL(kOriginURL);
  form.date_last_used = base::Time::Now();

  std::vector<password_manager::PasswordForm> results;
  results.push_back(form);

  RegistrationRequestParams params = BuildRegistrationRequestParams({});

  client_->SetAutomaticPasskeyUpgradeEnabled(false);
  EXPECT_FALSE(
      passkey_tab_helper()->HasAutomaticPasskeyUpgradeEligibility(params));
  EXPECT_FALSE(CanPerformAutomaticPasskeyUpgrade(params, results));

  client_->SetAutomaticPasskeyUpgradeEnabled(true);
  EXPECT_TRUE(
      passkey_tab_helper()->HasAutomaticPasskeyUpgradeEligibility(params));
  EXPECT_TRUE(CanPerformAutomaticPasskeyUpgrade(params, results));
}

// Tests that automatic passkey upgrade is allowed when only `date_last_filled`
// is recent.
TEST_F(PasskeyTabHelperTest, AutomaticPasskeyUpgradeDateLastFilled) {
  passkey_tab_helper()->RecordPasswordLogin(
      "", url::Origin::Create(GURL(kOriginURL)));

  password_manager::PasswordForm form;
  form.username_value = u"";
  form.url = GURL(kOriginURL);
  form.date_last_used = base::Time();
  form.date_created = base::Time();
  form.date_last_filled = base::Time::Now();

  std::vector<password_manager::PasswordForm> results;
  results.push_back(form);

  RegistrationRequestParams params = BuildRegistrationRequestParams({});

  EXPECT_TRUE(CanPerformAutomaticPasskeyUpgrade(params, results));
}

// Tests that automatic passkey upgrade is allowed when only `date_created` is
// recent.
TEST_F(PasskeyTabHelperTest, AutomaticPasskeyUpgradeDateCreated) {
  passkey_tab_helper()->RecordPasswordLogin(
      "", url::Origin::Create(GURL(kOriginURL)));

  password_manager::PasswordForm form;
  form.username_value = u"";
  form.url = GURL(kOriginURL);
  form.date_last_used = base::Time();
  form.date_last_filled = base::Time::Now();
  form.date_created = base::Time::Now();

  std::vector<password_manager::PasswordForm> results;
  results.push_back(form);

  RegistrationRequestParams params = BuildRegistrationRequestParams({});

  EXPECT_TRUE(CanPerformAutomaticPasskeyUpgrade(params, results));
}

// Tests that automatic passkey upgrade is denied if the credential has
// `blocked_by_user` set to true.
TEST_F(PasskeyTabHelperTest, AutomaticPasskeyUpgradeBlockedByUser) {
  passkey_tab_helper()->RecordPasswordLogin(
      "", url::Origin::Create(GURL(kOriginURL)));

  password_manager::PasswordForm form;
  form.username_value = u"";
  form.url = GURL(kOriginURL);
  form.date_last_used = base::Time::Now();
  form.blocked_by_user = true;

  std::vector<password_manager::PasswordForm> results;
  results.push_back(form);

  RegistrationRequestParams params = BuildRegistrationRequestParams({});

  EXPECT_FALSE(CanPerformAutomaticPasskeyUpgrade(params, results));
}

// Tests that automatic passkey upgrade is not permitted in off-the-record mode.
TEST_F(PasskeyTabHelperTest, AutomaticPasskeyUpgradeOffTheRecordDenied) {
  fake_browser_state_.SetOffTheRecord(true);
  passkey_tab_helper()->RecordPasswordLogin(
      "", url::Origin::Create(GURL(kOriginURL)));

  password_manager::PasswordForm form;
  form.username_value = u"";
  form.url = GURL(kOriginURL);
  form.date_last_used = base::Time::Now();

  IOSPasskeyClient::RequestInfo request_info(web::kMainFakeFrameId,
                                             kFakeRequestId);
  device::PublicKeyCredentialRpEntity rp_entity(kRpId);
  std::vector<uint8_t> challenge;
  PasskeyRequestParams::RequestType request_type =
      PasskeyRequestParams::RequestType::kConditionalCreate;
  PasskeyExtensionData extension_data;
  PasskeyRequestParams request_params(
      std::move(request_info), std::move(rp_entity), std::move(challenge),
      device::UserVerificationRequirement::kPreferred, request_type,
      std::move(extension_data));
  device::PublicKeyCredentialUserEntity user_entity;
  RegistrationRequestParams params(
      std::move(request_params), std::move(user_entity),
      /*exclude_credentials=*/{}, device::CoseAlgorithmIdentifier::kEs256);

  EXPECT_FALSE(
      passkey_tab_helper()->HasAutomaticPasskeyUpgradeEligibility(params));
  EXPECT_FALSE(CanPerformAutomaticPasskeyUpgrade(params, {form}));
}

// Tests that a conditional create request does not fetch keys or show creation
// UI when automatic passkey upgrades are disabled in prefs.
TEST_F(PasskeyTabHelperTest, ConditionalCreateUpgradePrefDisabled) {
  passkey_tab_helper()->RecordPasswordLogin(
      "", url::Origin::Create(GURL(kOriginURL)));
  client_->SetAutomaticPasskeyUpgradeEnabled(false);

  SetUpWebFramesManagerAndWebFrame(GURL(kOriginURL));
  SetUpIOSPasswordManagerDriver();

  password_manager::PasswordForm form;
  form.username_value = u"";
  form.url = GURL(kOriginURL);
  form.date_last_used = base::Time::Now();
  test_password_store_->AddLogin(password_manager::FromPasswordForm(form));
  base::RunLoop().RunUntilIdle();

  IOSPasskeyClient::RequestInfo request_info(web::kMainFakeFrameId,
                                             kFakeRequestId);
  device::PublicKeyCredentialRpEntity rp_entity(kRpId);
  std::vector<uint8_t> challenge;
  PasskeyRequestParams::RequestType request_type =
      PasskeyRequestParams::RequestType::kConditionalCreate;
  PasskeyExtensionData extension_data;
  PasskeyRequestParams request_params(
      std::move(request_info), std::move(rp_entity), std::move(challenge),
      device::UserVerificationRequirement::kPreferred, request_type,
      std::move(extension_data));
  device::PublicKeyCredentialUserEntity user_entity;
  RegistrationRequestParams params(
      std::move(request_params), std::move(user_entity),
      /*exclude_credentials=*/{}, device::CoseAlgorithmIdentifier::kEs256);

  passkey_tab_helper()->HandleCreateRequestedEvent(std::move(params));

  EXPECT_FALSE(client_->DidShowCreationBottomSheet());
  EXPECT_FALSE(client_->DidFetchTrustedVaultKeys());
}

// Tests that a successful conditional create automatic passkey upgrade shows
// the passkey creation infobar without triggering `OnPasskeyCreated()`.
TEST_F(PasskeyTabHelperTest,
       ConditionalCreateUpgradeShowsInfobarWithoutOnPasskeyCreated) {
  passkey_tab_helper()->RecordPasswordLogin(
      kUsername, url::Origin::Create(GURL(kOriginURL)));
  SetUpWebFramesManagerAndWebFrame(GURL(kOriginURL));
  SetUpIOSPasswordManagerDriver();

  password_manager::PasswordForm form;
  form.username_value = kUsername16;
  form.url = GURL(kOriginURL);
  form.date_last_used = base::Time::Now();
  base::test::TestFuture<void> add_login_future;
  test_password_store_->AddLogin(password_manager::FromPasswordForm(form),
                                 add_login_future.GetCallback());
  ASSERT_TRUE(add_login_future.Wait());

  IOSPasskeyClient::RequestInfo request_info(web::kMainFakeFrameId,
                                             kFakeRequestId);
  device::PublicKeyCredentialRpEntity rp_entity(kRpId);
  std::vector<uint8_t> challenge;
  PasskeyRequestParams request_params(
      std::move(request_info), std::move(rp_entity), std::move(challenge),
      device::UserVerificationRequirement::kPreferred,
      PasskeyRequestParams::RequestType::kConditionalCreate,
      PasskeyExtensionData());
  device::PublicKeyCredentialUserEntity user_entity({1, 2, 3}, kUsername,
                                                    kUserDisplayName);
  RegistrationRequestParams params(
      std::move(request_params), std::move(user_entity),
      /*exclude_credentials=*/{}, device::CoseAlgorithmIdentifier::kEs256);

  passkey_tab_helper()->HandleCreateRequestedEvent(std::move(params));

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return client_->DidShowPasskeyCreationInfobar(); }));
  EXPECT_EQ(1u, client_->show_passkey_creation_infobar_count());
  ASSERT_TRUE(client_->last_infobar_passkey());
  EXPECT_EQ(kRpId, client_->last_infobar_passkey()->rp_id());
  EXPECT_EQ(kUsername, client_->last_infobar_passkey()->user_name());
  EXPECT_FALSE(client_->DidShowCreationBottomSheet());
  EXPECT_FALSE(client_->DidOnPasskeyCreated());
  EXPECT_EQ(client_->last_allow_trusted_vault_ui(), std::optional<bool>(false));
  EXPECT_EQ(client_->last_user_verification_status(),
            PasskeyUserVerificationStatus::kNotRequired);
}

// Tests that a conditional create request defers to the renderer without
// creating a passkey when silent trusted vault key fetching returns no keys.
TEST_F(PasskeyTabHelperTest,
       ConditionalCreateWithEmptyTrustedVaultKeysDefersToRenderer) {
  client_->SetTrustedVaultKeys({});
  passkey_tab_helper()->RecordPasswordLogin(
      kUsername, url::Origin::Create(GURL(kOriginURL)));
  SetUpWebFramesManagerAndWebFrame(GURL(kOriginURL));
  SetUpIOSPasswordManagerDriver();

  password_manager::PasswordForm form;
  form.username_value = kUsername16;
  form.url = GURL(kOriginURL);
  form.date_last_used = base::Time::Now();
  base::test::TestFuture<void> add_login_future;
  test_password_store_->AddLogin(password_manager::FromPasswordForm(form),
                                 add_login_future.GetCallback());
  ASSERT_TRUE(add_login_future.Wait());

  IOSPasskeyClient::RequestInfo request_info(web::kMainFakeFrameId,
                                             kFakeRequestId);
  device::PublicKeyCredentialRpEntity rp_entity(kRpId);
  PasskeyRequestParams request_params(
      std::move(request_info), std::move(rp_entity), /*challenge=*/{},
      device::UserVerificationRequirement::kPreferred,
      PasskeyRequestParams::RequestType::kConditionalCreate,
      PasskeyExtensionData());
  device::PublicKeyCredentialUserEntity user_entity({1, 2, 3}, kUsername,
                                                    kUserDisplayName);
  RegistrationRequestParams params(
      std::move(request_params), std::move(user_entity),
      /*exclude_credentials=*/{}, device::CoseAlgorithmIdentifier::kEs256);

  passkey_tab_helper()->HandleCreateRequestedEvent(std::move(params));

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return client_->DidFetchTrustedVaultKeys(); }));
  EXPECT_EQ(client_->last_allow_trusted_vault_ui(), std::optional<bool>(false));
  EXPECT_EQ(client_->last_user_verification_status(),
            PasskeyUserVerificationStatus::kNotRequired);
  EXPECT_FALSE(client_->DidShowPasskeyCreationInfobar());
  EXPECT_FALSE(client_->DidShowCreationBottomSheet());
  EXPECT_FALSE(client_->DidOnPasskeyCreated());
  EXPECT_TRUE(passkey_model_->IsEmpty());
  EXPECT_NE(GetLastJavaScriptCall().find(kDeferToRendererJsCall),
            std::u16string::npos);
}

// Tests that a conditional create request in off-the-record mode defers to the
// renderer without showing the incognito interstitial, fetching keys, or
// triggering remote validation.
TEST_F(PasskeyTabHelperTest, ConditionalCreateOffTheRecordDefersToRenderer) {
  fake_browser_state_.SetOffTheRecord(true);
  SetUpWebFramesManagerAndWebFrame(GURL(kOriginURL));

  IOSPasskeyClient::RequestInfo request_info(web::kMainFakeFrameId,
                                             kFakeRequestId);
  device::PublicKeyCredentialRpEntity rp_entity(kRpId);
  std::vector<uint8_t> challenge;
  PasskeyRequestParams::RequestType request_type =
      PasskeyRequestParams::RequestType::kConditionalCreate;
  PasskeyExtensionData extension_data;
  PasskeyRequestParams request_params(
      std::move(request_info), std::move(rp_entity), std::move(challenge),
      device::UserVerificationRequirement::kPreferred, request_type,
      std::move(extension_data));
  device::PublicKeyCredentialUserEntity user_entity;
  RegistrationRequestParams params(
      std::move(request_params), std::move(user_entity),
      /*exclude_credentials=*/{}, device::CoseAlgorithmIdentifier::kEs256);

  passkey_tab_helper()->HandleCreateRequestedEvent(std::move(params));

  EXPECT_FALSE(passkey_tab_helper()->HasPendingValidationForTesting());

  web::FakeWebFramesManager* frames_manager =
      static_cast<web::FakeWebFramesManager*>(
          fake_web_state_.GetWebFramesManager(
              PasskeyJavaScriptFeature::GetInstance()
                  ->GetSupportedContentWorld()));
  web::FakeWebFrame* frame = static_cast<web::FakeWebFrame*>(
      frames_manager->GetFrameWithId(web::kMainFakeFrameId));

  EXPECT_FALSE(client_->DidShowInterstitial());
  EXPECT_FALSE(client_->DidShowCreationBottomSheet());
  EXPECT_FALSE(client_->DidFetchTrustedVaultKeys());
  EXPECT_NE(frame->GetLastJavaScriptCall().find(kDeferToRendererJsCall),
            std::u16string::npos);
  histogram_tester_.ExpectTotalCount(
      kWebAuthenticationIOSContentAreaEventHistogram, 0);
  histogram_tester_.ExpectBucketCount(
      kWebAuthenticationIOSContentAreaEventHistogram,
      static_cast<int>(kIncognitoInterstitialShown), 0);
}

// Tests that a passkey assertion request defers back to the renderer when
// OriginAllowedToMakeWebAuthnRequests check fails.
TEST_F(PasskeyTabHelperTest, HandleGetRequestedEventDefersOnInvalidOrigin) {
  SetUpWebFramesManagerAndWebFrame(GURL(kInsecureOriginURL));
  SetUpIOSPasswordManagerDriver();

  passkey_tab_helper()->HandleGetRequestedEvent(
      BuildAssertionRequestParams({}));

  web::FakeWebFramesManager* frames_manager =
      static_cast<web::FakeWebFramesManager*>(
          fake_web_state_.GetWebFramesManager(
              PasskeyJavaScriptFeature::GetInstance()
                  ->GetSupportedContentWorld()));
  web::FakeWebFrame* frame = static_cast<web::FakeWebFrame*>(
      frames_manager->GetFrameWithId(web::kMainFakeFrameId));

  EXPECT_NE(frame->GetLastJavaScriptCall().find(kDeferToRendererJsCall),
            std::u16string::npos);
}

// Tests that a passkey registration request defers back to the renderer when
// OriginAllowedToMakeWebAuthnRequests check fails.
TEST_F(PasskeyTabHelperTest, HandleCreateRequestedEventDefersOnInvalidOrigin) {
  SetUpWebFramesManagerAndWebFrame(GURL(kInsecureOriginURL));
  SetUpIOSPasswordManagerDriver();

  passkey_tab_helper()->HandleCreateRequestedEvent(
      BuildRegistrationRequestParams({}));

  web::FakeWebFramesManager* frames_manager =
      static_cast<web::FakeWebFramesManager*>(
          fake_web_state_.GetWebFramesManager(
              PasskeyJavaScriptFeature::GetInstance()
                  ->GetSupportedContentWorld()));
  web::FakeWebFrame* frame = static_cast<web::FakeWebFrame*>(
      frames_manager->GetFrameWithId(web::kMainFakeFrameId));

  EXPECT_NE(frame->GetLastJavaScriptCall().find(kDeferToRendererJsCall),
            std::u16string::npos);
}

// Tests that when a passkey creation request is initiated from a cross-origin
// iframe, the client data JSON is built with the correct top origin and
// is_cross_origin_iframe = true.
TEST_F(PasskeyTabHelperTest, StartPasskeyCreationFromCrossOriginIframe) {
  // Set up main frame and same-site cross-origin subframe.
  web::ContentWorld passkey_world =
      PasskeyJavaScriptFeature::GetInstance()->GetSupportedContentWorld();
  auto frames_manager = std::make_unique<web::FakeWebFramesManager>();

  auto main_frame =
      web::FakeWebFrame::Create(web::kMainFakeFrameId, /*is_main_frame=*/true,
                                GURL("https://example.com"));
  main_frame->set_browser_state(&fake_browser_state_);
  frames_manager->AddWebFrame(std::move(main_frame));

  auto sub_frame =
      web::FakeWebFrame::Create(web::kChildFakeFrameId, /*is_main_frame=*/false,
                                GURL("https://sub.example.com"));
  sub_frame->set_browser_state(&fake_browser_state_);
  web::FakeWebFrame* sub_frame_ptr = sub_frame.get();
  frames_manager->AddWebFrame(std::move(sub_frame));

  fake_web_state_.SetWebFramesManager(passkey_world, std::move(frames_manager));
  SetUpIOSPasswordManagerDriver();

  // Handle the creation request.
  RegistrationRequestParams params = BuildRegistrationRequestParams(
      /*exclude_credentials=*/{},
      device::UserVerificationRequirement::kPreferred, kFakeRequestId,
      web::kChildFakeFrameId);

  passkey_tab_helper()->HandleCreateRequestedEvent(std::move(params));
  EXPECT_TRUE(client_->DidShowCreationBottomSheet());

  // Trigger start of creation.
  passkey_tab_helper()->StartPasskeyCreation(kFakeRequestId,
                                             /*did_complete_uv=*/false);
  EXPECT_TRUE(client_->DidFetchTrustedVaultKeys());
  EXPECT_EQ(client_->last_allow_trusted_vault_ui(), std::optional<bool>(true));
  ASSERT_TRUE(client_->DidShowPasskeyCreationInfobar());
  EXPECT_EQ(1u, client_->show_passkey_creation_infobar_count());
  ASSERT_TRUE(client_->last_infobar_passkey());
  EXPECT_EQ(kRpId, client_->last_infobar_passkey()->rp_id());
  EXPECT_TRUE(client_->DidOnPasskeyCreated());

  // Verify that ResolveAttestationRequest was called on the subframe with the
  // correct client data JSON.
  std::u16string last_call = sub_frame_ptr->GetLastJavaScriptCall();
  EXPECT_NE(last_call.find(u"resolveAttestationRequest"), std::u16string::npos);
  EXPECT_NE(last_call.find(u"\\\"crossOrigin\\\":true"), std::u16string::npos);
  EXPECT_NE(last_call.find(u"\\\"topOrigin\\\":\\\"https://example.com\\\""),
            std::u16string::npos);
}

// Tests that when a passkey creation request is initiated and the passkey model
// already contains a passkey in the exclude list, an InvalidStateError is
// returned to the website.
TEST_F(PasskeyTabHelperTest, StartPasskeyCreationWithExcludedCredential) {
  SetUpWebFramesManagerAndWebFrame(GURL(kOriginURL));
  SetUpIOSPasswordManagerDriver();

  // Add passkey with kCredentialId to the passkey model.
  sync_pb::WebauthnCredentialSpecifics passkey = GetTestPasskey(kCredentialId);
  passkey_model_->AddNewPasskeyForTesting(std::move(passkey));

  web::FakeWebFramesManager* frames_manager =
      static_cast<web::FakeWebFramesManager*>(
          fake_web_state_.GetWebFramesManager(
              PasskeyJavaScriptFeature::GetInstance()
                  ->GetSupportedContentWorld()));
  web::FakeWebFrame* frame = static_cast<web::FakeWebFrame*>(
      frames_manager->GetFrameWithId(web::kMainFakeFrameId));

  // Build registration params with kCredentialId in the exclude credentials
  // list.
  std::vector<device::PublicKeyCredentialDescriptor> exclude_credentials;
  exclude_credentials.push_back(
      {device::CredentialType::kPublicKey, AsByteVector(kCredentialId)});
  RegistrationRequestParams params = BuildRegistrationRequestParams(
      exclude_credentials, device::UserVerificationRequirement::kPreferred,
      kFakeRequestId, web::kMainFakeFrameId);

  // Handle creation request.
  passkey_tab_helper()->HandleCreateRequestedEvent(std::move(params));
  EXPECT_TRUE(client_->DidShowCreationBottomSheet());

  // Trigger start of creation.
  passkey_tab_helper()->StartPasskeyCreation(kFakeRequestId,
                                             /*did_complete_uv=*/false);

  // Verify that keys were NOT fetched.
  EXPECT_FALSE(client_->DidFetchTrustedVaultKeys());
  EXPECT_FALSE(client_->DidOnPasskeyCreated());

  // Verify that rejectPasskeyRequest was called on the frame with the correct
  // error parameters.
  std::u16string last_call = frame->GetLastJavaScriptCall();
  EXPECT_NE(last_call.find(u"rejectPasskeyRequest"), std::u16string::npos);
  EXPECT_NE(last_call.find(
                base::UTF8ToUTF16(std::string_view(kInvalidStateErrorName))),
            std::u16string::npos);
  EXPECT_NE(last_call.find(base::UTF8ToUTF16(
                std::string_view(kCredentialExcludedErrorMessage))),
            std::u16string::npos);
}

// Tests that when the passkey model is not ready, assertion requests are
// queued and then executed when the model becomes ready.
TEST_F(PasskeyTabHelperTest, GetRequestedDeferredUntilModelReady) {
  SetUpWebFramesManagerAndWebFrame(GURL(kOriginURL));
  SetUpIOSPasswordManagerDriver();
  SetUpChildFrameRegistrarAndRegisterFrame(web::kMainFakeFrameId,
                                           kMainRemoteFrameId);

  // Make model not ready.
  static_cast<TestPasskeyModel*>(passkey_model_.get())->SetReady(false);

  // Send get request.
  AssertionRequestParams params = BuildTestAssertionRequestParams(
      /*allow_credentials=*/{}, device::UserVerificationRequirement::kPreferred,
      kFakeRequestId, web::kMainFakeFrameId, kMainRemoteFrameId);
  passkey_tab_helper()->HandleGetRequestedEvent(std::move(params));

  // Suggestion sheet should NOT be shown.
  EXPECT_FALSE(client_->DidShowSuggestionBottomSheet());

  // Make model ready.
  static_cast<TestPasskeyModel*>(passkey_model_.get())->SetReady(true);

  // Suggestion sheet should now be shown.
  EXPECT_TRUE(client_->DidShowSuggestionBottomSheet());
}

// Tests that when the passkey model is not ready, registration requests are
// queued and then executed when the model becomes ready.
TEST_F(PasskeyTabHelperTest, CreateRequestedDeferredUntilModelReady) {
  SetUpWebFramesManagerAndWebFrame(GURL(kOriginURL));
  SetUpIOSPasswordManagerDriver();

  // Make model not ready.
  static_cast<TestPasskeyModel*>(passkey_model_.get())->SetReady(false);

  // Send create request.
  RegistrationRequestParams params = BuildRegistrationRequestParams({});
  passkey_tab_helper()->HandleCreateRequestedEvent(std::move(params));

  // Creation bottom sheet should NOT be shown.
  EXPECT_FALSE(client_->DidShowCreationBottomSheet());

  // Make model ready.
  static_cast<TestPasskeyModel*>(passkey_model_.get())->SetReady(true);

  // Creation bottom sheet should now be shown.
  EXPECT_TRUE(client_->DidShowCreationBottomSheet());
}
// Tests that when neither the passkey model nor the web frame is ready when the
// request is made, and the passkey model becomes ready first, followed by the
// web frame, the request is executed successfully.
TEST_F(PasskeyTabHelperTest, SequentiallyAvailable_ModelThenFrame) {
  web::FakeWebFramesManager* frames_manager_ptr =
      SetUpWebFramesManagerWithoutFrame();

  SetUpIOSPasswordManagerDriver();
  SetUpChildFrameRegistrarAndRegisterFrame(web::kMainFakeFrameId,
                                           kMainRemoteFrameId);

  // Make passkey model not ready.
  static_cast<TestPasskeyModel*>(passkey_model_.get())->SetReady(false);

  // Send get request.
  AssertionRequestParams params = BuildTestAssertionRequestParams(
      /*allow_credentials=*/{}, device::UserVerificationRequirement::kPreferred,
      kFakeRequestId, web::kMainFakeFrameId, kMainRemoteFrameId);
  passkey_tab_helper()->HandleGetRequestedEvent(std::move(params));

  // Neither ready -> shouldn't show suggestion sheet.
  EXPECT_FALSE(client_->DidShowSuggestionBottomSheet());

  // Make the model ready first.
  static_cast<TestPasskeyModel*>(passkey_model_.get())->SetReady(true);

  // Model is ready but frame is still not ready -> shouldn't show suggestion
  // sheet.
  EXPECT_FALSE(client_->DidShowSuggestionBottomSheet());

  // Make the web frame available in both content worlds.
  auto autofill_frame = web::FakeWebFrame::CreateMainWebFrame(GURL(kOriginURL));
  autofill_frame->set_browser_state(&fake_browser_state_);
  static_cast<web::FakeWebFramesManager*>(
      fake_web_state_.GetWebFramesManager(
          autofill::AutofillJavaScriptFeature::GetInstance()
              ->GetSupportedContentWorld()))
      ->AddWebFrame(std::move(autofill_frame));

  auto frame = web::FakeWebFrame::CreateMainWebFrame(GURL(kOriginURL));
  frame->set_browser_state(&fake_browser_state_);
  frames_manager_ptr->AddWebFrame(std::move(frame));

  // Now both are ready -> suggestion sheet should be shown!
  EXPECT_TRUE(client_->DidShowSuggestionBottomSheet());
}

// Tests that when neither the passkey model nor the web frame is ready when the
// request is made, and the web frame becomes ready first, followed by the
// passkey model, the request is executed successfully.
TEST_F(PasskeyTabHelperTest, SequentiallyAvailable_FrameThenModel) {
  web::FakeWebFramesManager* frames_manager_ptr =
      SetUpWebFramesManagerWithoutFrame();

  SetUpIOSPasswordManagerDriver();
  SetUpChildFrameRegistrarAndRegisterFrame(web::kMainFakeFrameId,
                                           kMainRemoteFrameId);

  // Make passkey model not ready.
  static_cast<TestPasskeyModel*>(passkey_model_.get())->SetReady(false);

  // Send get request.
  AssertionRequestParams params = BuildTestAssertionRequestParams(
      /*allow_credentials=*/{}, device::UserVerificationRequirement::kPreferred,
      kFakeRequestId, web::kMainFakeFrameId, kMainRemoteFrameId);
  passkey_tab_helper()->HandleGetRequestedEvent(std::move(params));

  // Neither ready -> shouldn't show suggestion sheet.
  EXPECT_FALSE(client_->DidShowSuggestionBottomSheet());

  // Make the web frame available first in both content worlds.
  auto autofill_frame = web::FakeWebFrame::CreateMainWebFrame(GURL(kOriginURL));
  autofill_frame->set_browser_state(&fake_browser_state_);
  static_cast<web::FakeWebFramesManager*>(
      fake_web_state_.GetWebFramesManager(
          autofill::AutofillJavaScriptFeature::GetInstance()
              ->GetSupportedContentWorld()))
      ->AddWebFrame(std::move(autofill_frame));

  auto frame = web::FakeWebFrame::CreateMainWebFrame(GURL(kOriginURL));
  frame->set_browser_state(&fake_browser_state_);
  frames_manager_ptr->AddWebFrame(std::move(frame));

  // Web frame is ready but model is still not ready -> shouldn't show
  // suggestion sheet.
  EXPECT_FALSE(client_->DidShowSuggestionBottomSheet());

  // Make the passkey model ready.
  static_cast<TestPasskeyModel*>(passkey_model_.get())->SetReady(true);

  // Now both are ready -> suggestion sheet should be shown!
  EXPECT_TRUE(client_->DidShowSuggestionBottomSheet());
}

// Tests that a passkey assertion request defers back to the renderer and
// returns early gracefully when the remote frame ID is empty.
TEST_F(PasskeyTabHelperTest, HandleAssertionEmptyRemoteFrameIdGraceful) {
  SetUpWebFramesManagerAndWebFrame(GURL(kOriginURL));
  SetUpIOSPasswordManagerDriver();
  SetUpChildFrameRegistrarAndRegisterFrame(web::kMainFakeFrameId,
                                           kMainRemoteFrameId);

  // Send a get request with an empty remote frame ID.
  AssertionRequestParams params = BuildTestAssertionRequestParams(
      /*allow_credentials=*/{}, device::UserVerificationRequirement::kPreferred,
      kFakeRequestId, web::kMainFakeFrameId, /*remote_frame_id=*/"");

  passkey_tab_helper()->HandleGetRequestedEvent(std::move(params));

  // The assertion request should defer back to the renderer.
  web::FakeWebFramesManager* frames_manager =
      static_cast<web::FakeWebFramesManager*>(
          fake_web_state_.GetWebFramesManager(
              PasskeyJavaScriptFeature::GetInstance()
                  ->GetSupportedContentWorld()));
  web::FakeWebFrame* frame = static_cast<web::FakeWebFrame*>(
      frames_manager->GetFrameWithId(web::kMainFakeFrameId));

  EXPECT_NE(frame->GetLastJavaScriptCall().find(kDeferToRendererJsCall),
            std::u16string::npos);

  // Verify that the suggestion bottom sheet was NOT shown.
  EXPECT_FALSE(client_->DidShowSuggestionBottomSheet());
}

// Tests that a passkey assertion request defers back to the renderer and
// returns early gracefully when the remote frame ID is malformed.
TEST_F(PasskeyTabHelperTest, HandleAssertionMalformedRemoteFrameIdGraceful) {
  SetUpWebFramesManagerAndWebFrame(GURL(kOriginURL));
  SetUpIOSPasswordManagerDriver();
  SetUpChildFrameRegistrarAndRegisterFrame(web::kMainFakeFrameId,
                                           kMainRemoteFrameId);

  // Send a get request with a malformed remote frame ID.
  AssertionRequestParams params = BuildTestAssertionRequestParams(
      /*allow_credentials=*/{}, device::UserVerificationRequirement::kPreferred,
      kFakeRequestId, web::kMainFakeFrameId,
      /*remote_frame_id=*/"malformed_frame_id");

  passkey_tab_helper()->HandleGetRequestedEvent(std::move(params));

  // The assertion request should defer back to the renderer.
  web::FakeWebFramesManager* frames_manager =
      static_cast<web::FakeWebFramesManager*>(
          fake_web_state_.GetWebFramesManager(
              PasskeyJavaScriptFeature::GetInstance()
                  ->GetSupportedContentWorld()));
  web::FakeWebFrame* frame = static_cast<web::FakeWebFrame*>(
      frames_manager->GetFrameWithId(web::kMainFakeFrameId));

  EXPECT_NE(frame->GetLastJavaScriptCall().find(kDeferToRendererJsCall),
            std::u16string::npos);

  // Verify that the suggestion bottom sheet was NOT shown.
  EXPECT_FALSE(client_->DidShowSuggestionBottomSheet());
}

// Tests that a passkey assertion request defers back to the renderer and does
// not populate the target frame's delegate when `remote_frame_token` resolves
// to a cross-origin frame.
TEST_F(PasskeyTabHelperTest,
       HandleAssertionCrossOriginRemoteFrameIdDefersToRenderer) {
  SetUpWebFramesManagerAndWebFrame(GURL(kOriginURL));
  SetUpIOSPasswordManagerDriver();
  SetUpChildFrameRegistrarAndRegisterFrame(web::kMainFakeFrameId,
                                           kMainRemoteFrameId);
  RegisterFrame(web::kChildFakeFrameId, kChildRemoteFrameId);

  // Add the cross-origin child frame to both the page world and isolated world.
  web::FakeWebFramesManager* passkey_frames_manager =
      static_cast<web::FakeWebFramesManager*>(
          fake_web_state_.GetWebFramesManager(
              PasskeyJavaScriptFeature::GetInstance()
                  ->GetSupportedContentWorld()));
  auto passkey_child_frame =
      web::FakeWebFrame::CreateChildWebFrame(GURL(kCrossOriginChildUrl));
  passkey_child_frame->set_browser_state(&fake_browser_state_);
  passkey_frames_manager->AddWebFrame(std::move(passkey_child_frame));

  web::FakeWebFramesManager* autofill_frames_manager =
      static_cast<web::FakeWebFramesManager*>(
          fake_web_state_.GetWebFramesManager(
              autofill::AutofillJavaScriptFeature::GetInstance()
                  ->GetSupportedContentWorld()));
  auto autofill_child_frame =
      web::FakeWebFrame::CreateChildWebFrame(GURL(kCrossOriginChildUrl));
  autofill_child_frame->set_browser_state(&fake_browser_state_);
  autofill_frames_manager->AddWebFrame(std::move(autofill_child_frame));

  // Add a passkey for the main frame's RP ID.
  passkey_model_->AddNewPasskeyForTesting(GetTestPasskey(kCredentialId));

  // Send an assertion request from the main frame (`kOriginURL`), but supply
  // the cross-origin child frame's `kChildRemoteFrameId`.
  AssertionRequestParams params = BuildTestAssertionRequestParams(
      /*allow_credentials=*/{}, device::UserVerificationRequirement::kPreferred,
      kFakeRequestId, web::kMainFakeFrameId, kChildRemoteFrameId);
  passkey_tab_helper()->HandleGetRequestedEvent(std::move(params));

  // The assertion request should defer back to the renderer on the main frame.
  web::FakeWebFrame* main_frame = static_cast<web::FakeWebFrame*>(
      passkey_frames_manager->GetFrameWithId(web::kMainFakeFrameId));
  ASSERT_TRUE(main_frame);
  EXPECT_NE(main_frame->GetLastJavaScriptCall().find(kDeferToRendererJsCall),
            std::u16string::npos);

  // Verify that the suggestion bottom sheet was NOT shown and the child frame's
  // delegate was not populated with credentials.
  EXPECT_FALSE(client_->DidShowSuggestionBottomSheet());
  IOSWebAuthnCredentialsDelegate* child_delegate =
      IOSWebAuthnCredentialsDelegateFactory::GetFactory(&fake_web_state_)
          ->GetDelegateForFrameId(web::kChildFakeFrameId);
  ASSERT_TRUE(child_delegate);
  EXPECT_FALSE(child_delegate->GetPasskeys().has_value());
}

// Tests that HandleSignalUnknownCredential hides the passkey matching the
// provided credential ID from the model when the origin is valid.
TEST_F(PasskeyTabHelperTest, HandleSignalUnknownCredentialEventSuccess) {
  SetUpWebFramesManagerAndWebFrame(GURL(kOriginURL));

  sync_pb::WebauthnCredentialSpecifics passkey = GetTestPasskey(kCredentialId);
  static_cast<TestPasskeyModel*>(passkey_model_.get())
      ->AddNewPasskeyForTesting(passkey);

  SignalUnknownCredentialParams params{kRpId, AsByteVector(kCredentialId)};

  passkey_tab_helper()->HandleSignalUnknownCredentialEvent(
      url::Origin::Create(GURL(kOriginURL)), std::move(params));

  // The passkey should now be marked as hidden.
  EXPECT_TRUE(GetPasskey(kCredentialId).hidden());
}

// Tests that HandleSignalUnknownCredentialEvent drops requests with invalid
// origins.
TEST_F(PasskeyTabHelperTest, HandleSignalUnknownCredentialEventInvalidOrigin) {
  SetUpWebFramesManagerAndWebFrame(GURL(kOriginURL));

  sync_pb::WebauthnCredentialSpecifics passkey = GetTestPasskey(kCredentialId);
  static_cast<TestPasskeyModel*>(passkey_model_.get())
      ->AddNewPasskeyForTesting(passkey);

  SignalUnknownCredentialParams params{"otherdomain.com",
                                       AsByteVector(kCredentialId)};

  // The call should be ignored and passkey remain unhidden.
  passkey_tab_helper()->HandleSignalUnknownCredentialEvent(
      url::Origin::Create(GURL(kOriginURL)), std::move(params));
  EXPECT_FALSE(GetPasskey(kCredentialId).hidden());
}

// Tests that HandleSignalUnknownCredentialEvent ignores requests when quota is
// exceeded.
TEST_F(PasskeyTabHelperTest, HandleSignalUnknownCredentialEventQuotaExceeded) {
  SetUpWebFramesManagerAndWebFrame(GURL(kOriginURL));

  sync_pb::WebauthnCredentialSpecifics passkey = GetTestPasskey(kCredentialId);
  static_cast<TestPasskeyModel*>(passkey_model_.get())
      ->AddNewPasskeyForTesting(passkey);

  const url::Origin origin = url::Origin::Create(GURL(kOriginURL));

  for (int i = 0; i < PasskeyChangeQuotaTracker::kMaxTokensPerRP; ++i) {
    SignalUnknownCredentialParams params{kRpId, AsByteVector(kCredentialId)};
    passkey_tab_helper()->HandleSignalUnknownCredentialEvent(origin,
                                                             std::move(params));
    static_cast<TestPasskeyModel*>(passkey_model_.get())
        ->UnhidePasskey(kCredentialId);
  }

  // Quota is now exhausted. Subsequent calls should be ignored.
  SignalUnknownCredentialParams params{kRpId, AsByteVector(kCredentialId)};
  passkey_tab_helper()->HandleSignalUnknownCredentialEvent(origin,
                                                           std::move(params));
  EXPECT_FALSE(GetPasskey(kCredentialId).hidden());
}

// Tests that HandleSignalCurrentUserDetailsEvent updates matching passkey user
// details in the model when the origin is valid.
TEST_F(PasskeyTabHelperTest, HandleSignalCurrentUserDetailsEventSuccess) {
  SetUpWebFramesManagerAndWebFrame(GURL(kOriginURL));

  sync_pb::WebauthnCredentialSpecifics passkey = GetTestPasskey(kCredentialId);
  static_cast<TestPasskeyModel*>(passkey_model_.get())
      ->AddNewPasskeyForTesting(passkey);

  const std::vector<uint8_t> user_id(passkey.user_id().begin(),
                                     passkey.user_id().end());
  SignalCurrentUserDetailsParams params{kRpId, user_id, "newname@example.com",
                                        "New Display Name"};

  passkey_tab_helper()->HandleSignalCurrentUserDetailsEvent(
      url::Origin::Create(GURL(kOriginURL)), std::move(params));

  // The passkey user details should now be updated in the model.
  sync_pb::WebauthnCredentialSpecifics updated_passkey =
      GetPasskey(kCredentialId);
  EXPECT_EQ(updated_passkey.user_name(), "newname@example.com");
  EXPECT_EQ(updated_passkey.user_display_name(), "New Display Name");
}

// Tests that HandleSignalCurrentUserDetailsEvent drops requests with invalid
// origins.
TEST_F(PasskeyTabHelperTest, HandleSignalCurrentUserDetailsEventInvalidOrigin) {
  SetUpWebFramesManagerAndWebFrame(GURL(kOriginURL));

  sync_pb::WebauthnCredentialSpecifics passkey = GetTestPasskey(kCredentialId);
  static_cast<TestPasskeyModel*>(passkey_model_.get())
      ->AddNewPasskeyForTesting(passkey);

  const std::vector<uint8_t> user_id(passkey.user_id().begin(),
                                     passkey.user_id().end());
  // Mismatched relying party ID / origin.
  SignalCurrentUserDetailsParams params{
      "otherdomain.com", user_id, "newname@example.com", "New Display Name"};

  passkey_tab_helper()->HandleSignalCurrentUserDetailsEvent(
      url::Origin::Create(GURL(kOriginURL)), std::move(params));

  // The passkey user details should remain unchanged.
  sync_pb::WebauthnCredentialSpecifics unchanged_passkey =
      GetPasskey(kCredentialId);
  EXPECT_NE(unchanged_passkey.user_name(), "newname@example.com");
  EXPECT_NE(unchanged_passkey.user_display_name(), "New Display Name");
}

// Tests that HandleSignalCurrentUserDetailsEvent ignores requests when quota is
// exceeded.
TEST_F(PasskeyTabHelperTest, HandleSignalCurrentUserDetailsEventQuotaExceeded) {
  SetUpWebFramesManagerAndWebFrame(GURL(kOriginURL));

  sync_pb::WebauthnCredentialSpecifics passkey = GetTestPasskey(kCredentialId);
  static_cast<TestPasskeyModel*>(passkey_model_.get())
      ->AddNewPasskeyForTesting(passkey);

  const url::Origin origin = url::Origin::Create(GURL(kOriginURL));
  const std::vector<uint8_t> user_id(passkey.user_id().begin(),
                                     passkey.user_id().end());

  for (int i = 0; i < PasskeyChangeQuotaTracker::kMaxTokensPerRP; ++i) {
    SignalCurrentUserDetailsParams params{
        kRpId, user_id, base::NumberToString(i), base::NumberToString(i)};
    passkey_tab_helper()->HandleSignalCurrentUserDetailsEvent(
        origin, std::move(params));
  }

  // Quota is now exhausted. Subsequent call should be ignored and passkey
  // details remain unchanged from previous iteration.
  SignalCurrentUserDetailsParams params{kRpId, user_id, "exhausted@example.com",
                                        "Exhausted"};
  passkey_tab_helper()->HandleSignalCurrentUserDetailsEvent(origin,
                                                            std::move(params));

  sync_pb::WebauthnCredentialSpecifics final_passkey =
      GetPasskey(kCredentialId);
  EXPECT_NE(final_passkey.user_name(), "exhausted@example.com");
  EXPECT_NE(final_passkey.user_display_name(), "Exhausted");
}

// Tests that HandleSignalAllAcceptedCredentialsEvent hides a passkey missing
// from the accepted list.
TEST_F(PasskeyTabHelperTest, HandleSignalAllAcceptedCredentialsEventHide) {
  SetUpWebFramesManagerAndWebFrame(GURL(kOriginURL));

  sync_pb::WebauthnCredentialSpecifics passkey = GetTestPasskey(kCredentialId);
  static_cast<TestPasskeyModel*>(passkey_model_.get())
      ->AddNewPasskeyForTesting(passkey);

  const std::vector<uint8_t> user_id(passkey.user_id().begin(),
                                     passkey.user_id().end());
  // Empty list of accepted credentials -> passkey should be hidden.
  SignalAllAcceptedCredentialsParams params{kRpId, user_id, {}};

  passkey_tab_helper()->HandleSignalAllAcceptedCredentialsEvent(
      url::Origin::Create(GURL(kOriginURL)), std::move(params));

  EXPECT_TRUE(GetPasskey(kCredentialId).hidden());
}

// Tests that HandleSignalAllAcceptedCredentialsEvent restores/unhides a passkey
// present in the accepted list.
TEST_F(PasskeyTabHelperTest, HandleSignalAllAcceptedCredentialsEventRestore) {
  SetUpWebFramesManagerAndWebFrame(GURL(kOriginURL));

  sync_pb::WebauthnCredentialSpecifics passkey = GetTestPasskey(kCredentialId);
  static_cast<TestPasskeyModel*>(passkey_model_.get())
      ->AddNewPasskeyForTesting(passkey);
  static_cast<TestPasskeyModel*>(passkey_model_.get())
      ->HidePasskey(kCredentialId, base::Time::Now());

  ASSERT_TRUE(GetPasskey(kCredentialId).hidden());

  const std::vector<uint8_t> user_id(passkey.user_id().begin(),
                                     passkey.user_id().end());
  SignalAllAcceptedCredentialsParams params{
      kRpId, user_id, {AsByteVector(kCredentialId)}};

  passkey_tab_helper()->HandleSignalAllAcceptedCredentialsEvent(
      url::Origin::Create(GURL(kOriginURL)), std::move(params));

  EXPECT_FALSE(GetPasskey(kCredentialId).hidden());
}

// Tests that HandleSignalAllAcceptedCredentialsEvent drops requests with
// invalid origins.
TEST_F(PasskeyTabHelperTest,
       HandleSignalAllAcceptedCredentialsEventInvalidOrigin) {
  SetUpWebFramesManagerAndWebFrame(GURL(kOriginURL));

  sync_pb::WebauthnCredentialSpecifics passkey = GetTestPasskey(kCredentialId);
  static_cast<TestPasskeyModel*>(passkey_model_.get())
      ->AddNewPasskeyForTesting(passkey);

  const std::vector<uint8_t> user_id(passkey.user_id().begin(),
                                     passkey.user_id().end());
  // Mismatched origin.
  SignalAllAcceptedCredentialsParams params{"otherdomain.com", user_id, {}};

  passkey_tab_helper()->HandleSignalAllAcceptedCredentialsEvent(
      url::Origin::Create(GURL(kOriginURL)), std::move(params));

  EXPECT_FALSE(GetPasskey(kCredentialId).hidden());
}

// Tests that HandleSignalAllAcceptedCredentialsEvent ignores requests when
// quota is exceeded.
TEST_F(PasskeyTabHelperTest,
       HandleSignalAllAcceptedCredentialsEventQuotaExceeded) {
  SetUpWebFramesManagerAndWebFrame(GURL(kOriginURL));

  sync_pb::WebauthnCredentialSpecifics passkey = GetTestPasskey(kCredentialId);
  static_cast<TestPasskeyModel*>(passkey_model_.get())
      ->AddNewPasskeyForTesting(passkey);

  const url::Origin origin = url::Origin::Create(GURL(kOriginURL));
  const std::vector<uint8_t> user_id(passkey.user_id().begin(),
                                     passkey.user_id().end());

  for (int i = 0; i < PasskeyChangeQuotaTracker::kMaxTokensPerRP; ++i) {
    SignalAllAcceptedCredentialsParams params{kRpId, user_id, {}};
    passkey_tab_helper()->HandleSignalAllAcceptedCredentialsEvent(
        origin, std::move(params));
    static_cast<TestPasskeyModel*>(passkey_model_.get())
        ->UnhidePasskey(kCredentialId);
  }

  // Quota is now exhausted. Subsequent call should be ignored and passkey
  // remains unhidden.
  SignalAllAcceptedCredentialsParams params{kRpId, user_id, {}};
  passkey_tab_helper()->HandleSignalAllAcceptedCredentialsEvent(
      origin, std::move(params));

  EXPECT_FALSE(GetPasskey(kCredentialId).hidden());
}

// Test that `PasswordManager.BrowserAssistedLogin.Type` is logged when a
// passkey assertion succeeds.
TEST_F(PasskeyTabHelperTest,
       StartPasskeyAssertionSuccessLogsBrowserAssistedLogin) {
  SetUpWebFramesManagerAndWebFrame(GURL(kOriginURL));
  SetUpIOSPasswordManagerDriver();
  SetUpChildFrameRegistrarAndRegisterFrame(web::kMainFakeFrameId,
                                           kMainRemoteFrameId);
  sync_pb::WebauthnCredentialSpecifics passkey = AddValidPasskey();

  // Handle get request.
  AssertionRequestParams params = BuildTestAssertionRequestParams(
      /*allow_credentials=*/{}, device::UserVerificationRequirement::kPreferred,
      kFakeRequestId, web::kMainFakeFrameId, kMainRemoteFrameId);
  passkey_tab_helper()->HandleGetRequestedEvent(std::move(params));
  EXPECT_TRUE(client_->DidShowSuggestionBottomSheet());

  base::HistogramTester histogram_tester;

  // Trigger start of assertion.
  passkey_tab_helper()->StartPasskeyAssertion(kFakeRequestId,
                                              passkey.credential_id(),
                                              /*did_complete_uv=*/false);
  EXPECT_TRUE(client_->DidFetchTrustedVaultKeys());
  EXPECT_EQ(client_->last_allow_trusted_vault_ui(), std::optional<bool>(true));

  // Verify that resolveAssertionRequest was called on the frame.
  web::FakeWebFramesManager* frames_manager =
      static_cast<web::FakeWebFramesManager*>(
          fake_web_state_.GetWebFramesManager(
              PasskeyJavaScriptFeature::GetInstance()
                  ->GetSupportedContentWorld()));
  web::FakeWebFrame* frame = static_cast<web::FakeWebFrame*>(
      frames_manager->GetFrameWithId(web::kMainFakeFrameId));
  std::u16string last_call = frame->GetLastJavaScriptCall();
  EXPECT_NE(last_call.find(u"resolveAssertionRequest"), std::u16string::npos);

  // Verify that PasswordManager.BrowserAssistedLogin.Type was logged.
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.BrowserAssistedLogin.Type",
      password_manager::metrics_util::BrowserAssistedLoginType::
          kPasskeyStoredInGPM,
      1);
  histogram_tester.ExpectUniqueSample(
      kWebAuthenticationIOSContentAreaEventHistogram,
      static_cast<int>(kGetResolvedGpm), 1);
  histogram_tester.ExpectUniqueSample(
      kWebAuthenticationIOSContentAreaEventModalHistogram,
      static_cast<int>(kGetResolvedGpm), 1);
  histogram_tester.ExpectTotalCount(
      kWebAuthenticationIOSContentAreaEventConditionalHistogram, 0);
}

// Tests that a successful passkey assertion updates the passkey's last used
// time.
TEST_F(PasskeyTabHelperTest, StartPasskeyAssertionSuccessUpdatesLastUsedTime) {
  sync_pb::WebauthnCredentialSpecifics passkey = AddValidPasskey();
  ASSERT_FALSE(GetPasskey(passkey.credential_id())
                   .has_last_used_time_windows_epoch_micros());

  task_environment_.FastForwardBy(base::Minutes(1));
  HandleGetRequestAndStartAssertion(passkey.credential_id());

  EXPECT_NE(GetLastJavaScriptCall().find(kResolveAssertionRequestJsCall),
            std::u16string::npos);
  EXPECT_EQ(
      GetPasskey(passkey.credential_id()).last_used_time_windows_epoch_micros(),
      base::Time::Now().ToDeltaSinceWindowsEpoch().InMicroseconds());
}

// Test that `PasswordManager.BrowserAssistedLogin.Type` is not logged when a
// passkey assertion request fails.
TEST_F(PasskeyTabHelperTest,
       StartPasskeyAssertionFailureDoesNotLogBrowserAssistedLogin) {
  SetUpWebFramesManagerAndWebFrame(GURL(kOriginURL));
  SetUpIOSPasswordManagerDriver();
  SetUpChildFrameRegistrarAndRegisterFrame(web::kMainFakeFrameId,
                                           kMainRemoteFrameId);

  // Handle get request.
  AssertionRequestParams params = BuildTestAssertionRequestParams(
      /*allow_credentials=*/{}, device::UserVerificationRequirement::kPreferred,
      kFakeRequestId, web::kMainFakeFrameId, kMainRemoteFrameId);
  passkey_tab_helper()->HandleGetRequestedEvent(std::move(params));
  EXPECT_TRUE(client_->DidShowSuggestionBottomSheet());

  base::HistogramTester histogram_tester;

  // Trigger start of assertion with a non-existent credential ID.
  passkey_tab_helper()->StartPasskeyAssertion(kFakeRequestId,
                                              "non_existent_credential_id",
                                              /*did_complete_uv=*/false);

  // Request should defer to renderer.
  web::FakeWebFramesManager* frames_manager =
      static_cast<web::FakeWebFramesManager*>(
          fake_web_state_.GetWebFramesManager(
              PasskeyJavaScriptFeature::GetInstance()
                  ->GetSupportedContentWorld()));
  web::FakeWebFrame* frame = static_cast<web::FakeWebFrame*>(
      frames_manager->GetFrameWithId(web::kMainFakeFrameId));
  std::u16string last_call = frame->GetLastJavaScriptCall();
  EXPECT_NE(last_call.find(kDeferToRendererJsCall), std::u16string::npos);

  // Verify that PasswordManager.BrowserAssistedLogin.Type was NOT logged.
  histogram_tester.ExpectTotalCount("PasswordManager.BrowserAssistedLogin.Type",
                                    0);
  histogram_tester.ExpectTotalCount(
      kWebAuthenticationIOSContentAreaEventHistogram, 0);
  histogram_tester.ExpectTotalCount(
      kWebAuthenticationIOSContentAreaEventModalHistogram, 0);
  histogram_tester.ExpectTotalCount(
      kWebAuthenticationIOSContentAreaEventConditionalHistogram, 0);
}

// Tests that device authorization keys aren't fetched, and that the request is
// deferred to the renderer, for a passkey in the `security_domain_encrypted`
// format if `kDeviceAuthorizationPasskeyDecryption` is disabled.
TEST_F(PasskeyTabHelperTest,
       SecurityDomainEncryptedPasskeyAssertionWithFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kDeviceAuthorizationPasskeyDecryption);
  passkey_model_->AddNewPasskeyForTesting(
      CreateSecurityDomainEncryptedPasskey());

  HandleGetRequestAndStartAssertion(kCredentialId);

  EXPECT_FALSE(client_->DidFetchDeviceAuthorizationKeys());
  EXPECT_TRUE(client_->DidFetchTrustedVaultKeys());
  EXPECT_NE(GetLastJavaScriptCall().find(kDeferToRendererJsCall),
            std::u16string::npos);
}

// Tests that device authorization keys aren't fetched, and the created passkey
// is encrypted in the `encrypted` format, if
// `kDeviceAuthorizationPasskeyEncryption` is disabled.
TEST_F(PasskeyTabHelperTest,
       PasskeyCreationDoesNotFetchDeviceAuthorizationKeysWithFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kDeviceAuthorizationPasskeyEncryption);

  HandleCreateRequestAndStartCreation();

  EXPECT_FALSE(client_->DidFetchDeviceAuthorizationKeys());
  EXPECT_TRUE(client_->DidFetchTrustedVaultKeys());
  EXPECT_TRUE(client_->DidShowPasskeyCreationInfobar());
  EXPECT_TRUE(client_->DidOnPasskeyCreated());
  EXPECT_NE(GetLastJavaScriptCall().find(kResolveAttestationRequestJsCall),
            std::u16string::npos);

  const std::vector<sync_pb::WebauthnCredentialSpecifics> passkeys =
      passkey_model_->GetPasskeys(PasskeyModel::AnyRp(),
                                  PasskeyModel::ShadowedCredentials::kInclude);
  ASSERT_EQ(passkeys.size(), 1u);
  EXPECT_TRUE(passkeys[0].has_encrypted());
  EXPECT_FALSE(passkeys[0].has_security_domain_encrypted());
  EXPECT_FALSE(passkeys[0].has_device_authorization_key_version());
}

// Tests that the trusted vault key version returned by `IOSPasskeyClient` is
// recorded on the created passkey.
TEST_F(PasskeyTabHelperTest, TrustedVaultKeyVersionIsStoredOnPasskeyCreation) {
  client_->SetTrustedVaultKeys({trusted_vault::TrustedVaultKeyAndVersion(
      std::vector<uint8_t>(32u, 1), /*version=*/7)});

  HandleCreateRequestAndStartCreation();

  const std::vector<sync_pb::WebauthnCredentialSpecifics> passkeys =
      passkey_model_->GetPasskeys(PasskeyModel::AnyRp(),
                                  PasskeyModel::ShadowedCredentials::kInclude);
  ASSERT_EQ(passkeys.size(), 1u);
  EXPECT_EQ(passkeys[0].key_version(), 7);
}

// Tests that passkey creation picks the highest-version trusted vault key
// (`back()`) when multiple keys are returned.
TEST_F(PasskeyTabHelperTest,
       PasskeyCreationWithMultipleTrustedVaultKeysUsesHighestVersion) {
  const std::vector<uint8_t> older_key(32u, 1);
  const std::vector<uint8_t> newest_key(32u, 2);
  client_->SetTrustedVaultKeys({
      trusted_vault::TrustedVaultKeyAndVersion(older_key, /*version=*/5),
      trusted_vault::TrustedVaultKeyAndVersion(newest_key, /*version=*/7),
  });

  HandleCreateRequestAndStartCreation();

  EXPECT_NE(GetLastJavaScriptCall().find(kResolveAttestationRequestJsCall),
            std::u16string::npos);
  const std::vector<sync_pb::WebauthnCredentialSpecifics> passkeys =
      passkey_model_->GetPasskeys(PasskeyModel::AnyRp(),
                                  PasskeyModel::ShadowedCredentials::kInclude);
  ASSERT_EQ(passkeys.size(), 1u);
  EXPECT_EQ(passkeys[0].key_version(), 7);
  sync_pb::WebauthnCredentialSpecifics_Encrypted decrypted;
  EXPECT_TRUE(passkey_model_utils::DecryptWebauthnCredentialSpecificsData(
      newest_key, /*device_authorization_key=*/{}, passkeys[0], &decrypted));
}

// Tests that passkey creation defers to the renderer when no trusted vault
// keys are returned.
TEST_F(PasskeyTabHelperTest,
       PasskeyCreationWithEmptyTrustedVaultKeysDefersToRenderer) {
  client_->SetTrustedVaultKeys({});

  HandleCreateRequestAndStartCreation();

  EXPECT_TRUE(client_->DidFetchTrustedVaultKeys());
  EXPECT_FALSE(client_->DidShowPasskeyCreationInfobar());
  EXPECT_FALSE(client_->DidOnPasskeyCreated());
  EXPECT_NE(GetLastJavaScriptCall().find(kDeferToRendererJsCall),
            std::u16string::npos);
  EXPECT_TRUE(passkey_model_->IsEmpty());
}

// Tests that passkey assertion selects the matching `key_version` when
// multiple trusted vault keys are returned.
TEST_F(PasskeyTabHelperTest,
       PasskeyAssertionWithMultipleKeysMatchesKeyVersion) {
  const trusted_vault::TrustedVaultKeyAndVersion key_v2(
      std::vector<uint8_t>(32u, 2), /*version=*/2);
  const std::vector<uint8_t> wrong_key(32u, 9);
  sync_pb::WebauthnCredentialSpecifics passkey = AddValidPasskey(kRpId, key_v2);
  client_->SetTrustedVaultKeys({
      trusted_vault::TrustedVaultKeyAndVersion(wrong_key, /*version=*/1),
      key_v2,
      trusted_vault::TrustedVaultKeyAndVersion(wrong_key, /*version=*/3),
  });

  HandleGetRequestAndStartAssertion(passkey.credential_id());

  EXPECT_NE(GetLastJavaScriptCall().find(kResolveAssertionRequestJsCall),
            std::u16string::npos);
}

// Tests that passkey assertion defers to the renderer instead of trial
// decrypting mismatched key versions when `key_version` is present.
TEST_F(PasskeyTabHelperTest,
       PasskeyAssertionWithMismatchedKeyVersionDefersToRenderer) {
  const std::vector<uint8_t> key_v1(32u, 1);
  const std::vector<uint8_t> wrong_key(32u, 9);
  sync_pb::WebauthnCredentialSpecifics passkey = AddValidPasskey(
      kRpId, trusted_vault::TrustedVaultKeyAndVersion(key_v1, /*version=*/2));
  client_->SetTrustedVaultKeys({
      trusted_vault::TrustedVaultKeyAndVersion(key_v1, /*version=*/1),
      trusted_vault::TrustedVaultKeyAndVersion(wrong_key, /*version=*/2),
  });

  HandleGetRequestAndStartAssertion(passkey.credential_id());

  EXPECT_TRUE(client_->DidFetchTrustedVaultKeys());
  EXPECT_NE(GetLastJavaScriptCall().find(kDeferToRendererJsCall),
            std::u16string::npos);
}

// Tests that passkey assertion falls back to trial decryption across multiple
// keys when `key_version` is unset.
TEST_F(PasskeyTabHelperTest,
       PasskeyAssertionWithoutKeyVersionFallsBackWithMultipleKeys) {
  const trusted_vault::TrustedVaultKeyAndVersion key_v1(
      std::vector<uint8_t>(32u, 1), /*version=*/1);
  const trusted_vault::TrustedVaultKeyAndVersion wrong_key(
      std::vector<uint8_t>(32u, 9), /*version=*/2);
  auto [passkey, public_key_spki_der] =
      passkey_model_utils::GeneratePasskeyAndEncryptSecrets(
          kRpId, {{1, 2, 3}, "test_user", "Test User"}, key_v1,
          /*device_authorization_key=*/std::nullopt,
          /*extension_input_data=*/{}, /*extension_output_data=*/nullptr,
          device::CoseAlgorithmIdentifier::kEs256);
  passkey.clear_key_version();
  passkey_model_->CreatePasskey(passkey);

  client_->SetTrustedVaultKeys({key_v1, wrong_key});

  HandleGetRequestAndStartAssertion(passkey.credential_id());

  EXPECT_NE(GetLastJavaScriptCall().find(kResolveAssertionRequestJsCall),
            std::u16string::npos);
}

// Tests that passkey assertion defers to the renderer when no trusted vault
// keys are returned.
TEST_F(PasskeyTabHelperTest,
       PasskeyAssertionWithEmptyTrustedVaultKeysDefersToRenderer) {
  sync_pb::WebauthnCredentialSpecifics passkey = AddValidPasskey();
  client_->SetTrustedVaultKeys({});

  HandleGetRequestAndStartAssertion(passkey.credential_id());

  EXPECT_TRUE(client_->DidFetchTrustedVaultKeys());
  EXPECT_NE(GetLastJavaScriptCall().find(kDeferToRendererJsCall),
            std::u16string::npos);
}

// Test fixture with `kDeviceAuthorizationPasskeyDecryption` and
// `kDeviceAuthorizationPasskeyEncryption` enabled.
class PasskeyTabHelperDeviceAuthorizationTest : public PasskeyTabHelperTest {
 public:
  PasskeyTabHelperDeviceAuthorizationTest() {
    feature_list_.InitWithFeatures(
        {features::kDeviceAuthorizationPasskeyDecryption,
         features::kDeviceAuthorizationPasskeyEncryption},
        {});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Tests that passkey creation fetches device authorization keys with ReAuth
// disallowed (pending creation bottom sheet dismissal support) and encrypts
// the passkey in the `security_domain_encrypted` format using the key with the
// highest version.
TEST_F(PasskeyTabHelperDeviceAuthorizationTest,
       SecurityDomainEncryptedPasskeyCreation) {
  DeviceAuthorizationKeys keys;
  DeviceAuthorizationKey* key1 = keys.add_keys();
  key1->set_version(kDeviceAuthorizationKeyVersion);
  key1->set_key("older_device_auth_key_0123456789");
  DeviceAuthorizationKey* key2 = keys.add_keys();
  key2->set_version(kOtherDeviceAuthorizationKeyVersion);
  key2->set_key(kDeviceAuthorizationKey);
  client_->SetDeviceAuthFetchResult(DeviceAuthFetchResult{std::move(keys)});

  HandleCreateRequestAndStartCreation();

  EXPECT_TRUE(client_->DidFetchDeviceAuthorizationKeys());
  EXPECT_EQ(client_->last_device_auth_allow_reauth(),
            std::optional<bool>(false));
  EXPECT_TRUE(client_->DidFetchTrustedVaultKeys());
  EXPECT_EQ(client_->last_allow_trusted_vault_ui(), std::optional<bool>(true));
  EXPECT_TRUE(client_->DidShowPasskeyCreationInfobar());
  EXPECT_TRUE(client_->DidOnPasskeyCreated());
  EXPECT_NE(GetLastJavaScriptCall().find(kResolveAttestationRequestJsCall),
            std::u16string::npos);

  const std::vector<sync_pb::WebauthnCredentialSpecifics> passkeys =
      passkey_model_->GetPasskeys(PasskeyModel::AnyRp(),
                                  PasskeyModel::ShadowedCredentials::kInclude);
  ASSERT_EQ(passkeys.size(), 1u);
  EXPECT_TRUE(passkeys[0].has_security_domain_encrypted());
  EXPECT_EQ(passkeys[0].device_authorization_key_version(),
            kOtherDeviceAuthorizationKeyVersion);
}

// Tests that passkey creation is deferred to the renderer, without fetching the
// trusted vault keys, if fetching device authorization keys fails.
TEST_F(PasskeyTabHelperDeviceAuthorizationTest,
       SecurityDomainEncryptedPasskeyCreationWithFetchError) {
  client_->SetDeviceAuthFetchResult(DeviceAuthFetchResult());

  HandleCreateRequestAndStartCreation();

  EXPECT_TRUE(client_->DidFetchDeviceAuthorizationKeys());
  EXPECT_FALSE(client_->DidFetchTrustedVaultKeys());
  EXPECT_FALSE(client_->DidShowPasskeyCreationInfobar());
  EXPECT_FALSE(client_->DidOnPasskeyCreated());
  EXPECT_NE(GetLastJavaScriptCall().find(kDeferToRendererJsCall),
            std::u16string::npos);
  EXPECT_TRUE(passkey_model_->IsEmpty());
}

// Tests that passkey creation is deferred to the renderer, without fetching the
// trusted vault keys, if the fetched device authorization keys list is empty.
TEST_F(PasskeyTabHelperDeviceAuthorizationTest,
       SecurityDomainEncryptedPasskeyCreationWithEmptyKeys) {
  client_->SetDeviceAuthFetchResult(
      DeviceAuthFetchResult{DeviceAuthorizationKeys()});

  HandleCreateRequestAndStartCreation();

  EXPECT_TRUE(client_->DidFetchDeviceAuthorizationKeys());
  EXPECT_FALSE(client_->DidFetchTrustedVaultKeys());
  EXPECT_FALSE(client_->DidShowPasskeyCreationInfobar());
  EXPECT_FALSE(client_->DidOnPasskeyCreated());
  EXPECT_NE(GetLastJavaScriptCall().find(kDeferToRendererJsCall),
            std::u16string::npos);
  EXPECT_TRUE(passkey_model_->IsEmpty());
}

// Tests that passkey creation is deferred to the renderer, without fetching the
// trusted vault keys, if ReAuth is required to fetch device authorization
// keys.
TEST_F(PasskeyTabHelperDeviceAuthorizationTest,
       SecurityDomainEncryptedPasskeyCreationWithReAuthRequired) {
  client_->SetDeviceAuthFetchResult(
      DeviceAuthFetchResult{DeviceAuthorizationReAuthParams()});

  HandleCreateRequestAndStartCreation();

  EXPECT_TRUE(client_->DidFetchDeviceAuthorizationKeys());
  EXPECT_FALSE(client_->DidFetchTrustedVaultKeys());
  EXPECT_FALSE(client_->DidShowPasskeyCreationInfobar());
  EXPECT_FALSE(client_->DidOnPasskeyCreated());
  EXPECT_NE(GetLastJavaScriptCall().find(kDeferToRendererJsCall),
            std::u16string::npos);
  EXPECT_TRUE(passkey_model_->IsEmpty());
}

// Tests that conditional create (automatic passkey upgrade) fetches device
// authorization keys with ReAuth disallowed and trusted vault keys silently,
// and encrypts the passkey in the `security_domain_encrypted` format.
TEST_F(PasskeyTabHelperDeviceAuthorizationTest,
       SecurityDomainEncryptedConditionalCreateDisallowsReAuth) {
  client_->SetDeviceAuthFetchResult(
      CreateDeviceAuthFetchResult(kDeviceAuthorizationKeyVersion));

  passkey_tab_helper()->RecordPasswordLogin(
      kUsername, url::Origin::Create(GURL(kOriginURL)));
  SetUpWebFramesManagerAndWebFrame(GURL(kOriginURL));
  SetUpIOSPasswordManagerDriver();

  password_manager::PasswordForm form;
  form.username_value = kUsername16;
  form.url = GURL(kOriginURL);
  form.date_last_used = base::Time::Now();
  base::test::TestFuture<void> add_login_future;
  test_password_store_->AddLogin(password_manager::FromPasswordForm(form),
                                 add_login_future.GetCallback());
  ASSERT_TRUE(add_login_future.Wait());

  IOSPasskeyClient::RequestInfo request_info(web::kMainFakeFrameId,
                                             kFakeRequestId);
  device::PublicKeyCredentialRpEntity rp_entity(kRpId);
  PasskeyRequestParams request_params(
      std::move(request_info), std::move(rp_entity), /*challenge=*/{},
      device::UserVerificationRequirement::kPreferred,
      PasskeyRequestParams::RequestType::kConditionalCreate,
      PasskeyExtensionData());
  device::PublicKeyCredentialUserEntity user_entity({1, 2, 3}, kUsername,
                                                    kUserDisplayName);
  RegistrationRequestParams params(
      std::move(request_params), std::move(user_entity),
      /*exclude_credentials=*/{}, device::CoseAlgorithmIdentifier::kEs256);

  passkey_tab_helper()->HandleCreateRequestedEvent(std::move(params));

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return client_->DidShowPasskeyCreationInfobar(); }));
  EXPECT_TRUE(client_->DidFetchDeviceAuthorizationKeys());
  EXPECT_EQ(client_->last_device_auth_allow_reauth(),
            std::optional<bool>(false));
  EXPECT_TRUE(client_->DidFetchTrustedVaultKeys());
  EXPECT_EQ(client_->last_allow_trusted_vault_ui(), std::optional<bool>(false));
  EXPECT_EQ(client_->last_user_verification_status(),
            PasskeyUserVerificationStatus::kNotRequired);
  EXPECT_FALSE(client_->DidOnPasskeyCreated());
  EXPECT_NE(GetLastJavaScriptCall().find(kResolveAttestationRequestJsCall),
            std::u16string::npos);

  const std::vector<sync_pb::WebauthnCredentialSpecifics> passkeys =
      passkey_model_->GetPasskeys(PasskeyModel::AnyRp(),
                                  PasskeyModel::ShadowedCredentials::kInclude);
  ASSERT_EQ(passkeys.size(), 1u);
  EXPECT_TRUE(passkeys[0].has_security_domain_encrypted());
  EXPECT_EQ(passkeys[0].device_authorization_key_version(),
            kDeviceAuthorizationKeyVersion);
}

// Tests that a passkey in the `security_domain_encrypted` format is used for
// assertion with the fetched device authorization and trusted vault keys.
TEST_F(PasskeyTabHelperDeviceAuthorizationTest,
       SecurityDomainEncryptedPasskeyAssertion) {
  passkey_model_->AddNewPasskeyForTesting(
      CreateSecurityDomainEncryptedPasskey());
  client_->SetDeviceAuthFetchResult(
      CreateDeviceAuthFetchResult(kDeviceAuthorizationKeyVersion));

  HandleGetRequestAndStartAssertion(kCredentialId);

  EXPECT_TRUE(client_->DidFetchDeviceAuthorizationKeys());
  EXPECT_EQ(client_->last_device_auth_allow_reauth(),
            std::optional<bool>(true));
  EXPECT_TRUE(client_->DidFetchTrustedVaultKeys());
  EXPECT_NE(GetLastJavaScriptCall().find(kResolveAssertionRequestJsCall),
            std::u16string::npos);
}

// Tests that the request is deferred to the renderer if no fetched device
// authorization key has the passkey's version. The mismatch is only detected
// when decrypting, after the trusted vault keys were fetched.
TEST_F(PasskeyTabHelperDeviceAuthorizationTest,
       SecurityDomainEncryptedPasskeyAssertionWithoutMatchingKey) {
  passkey_model_->AddNewPasskeyForTesting(
      CreateSecurityDomainEncryptedPasskey());
  client_->SetDeviceAuthFetchResult(
      CreateDeviceAuthFetchResult(kOtherDeviceAuthorizationKeyVersion));

  HandleGetRequestAndStartAssertion(kCredentialId);

  EXPECT_TRUE(client_->DidFetchDeviceAuthorizationKeys());
  EXPECT_TRUE(client_->DidFetchTrustedVaultKeys());
  EXPECT_NE(GetLastJavaScriptCall().find(kDeferToRendererJsCall),
            std::u16string::npos);
}

// Tests that the request is deferred to the renderer, without fetching the
// trusted vault keys, if fetching device authorization keys fails.
TEST_F(PasskeyTabHelperDeviceAuthorizationTest,
       SecurityDomainEncryptedPasskeyAssertionWithFetchError) {
  passkey_model_->AddNewPasskeyForTesting(
      CreateSecurityDomainEncryptedPasskey());
  client_->SetDeviceAuthFetchResult(DeviceAuthFetchResult());

  HandleGetRequestAndStartAssertion(kCredentialId);

  EXPECT_TRUE(client_->DidFetchDeviceAuthorizationKeys());
  EXPECT_FALSE(client_->DidFetchTrustedVaultKeys());
  EXPECT_NE(GetLastJavaScriptCall().find(kDeferToRendererJsCall),
            std::u16string::npos);
}

// Tests that the request is deferred to the renderer, without fetching the
// trusted vault keys, if ReAuth is required to fetch device authorization
// keys.
TEST_F(PasskeyTabHelperDeviceAuthorizationTest,
       SecurityDomainEncryptedPasskeyAssertionWithReAuthRequired) {
  passkey_model_->AddNewPasskeyForTesting(
      CreateSecurityDomainEncryptedPasskey());
  client_->SetDeviceAuthFetchResult(
      DeviceAuthFetchResult{DeviceAuthorizationReAuthParams()});

  HandleGetRequestAndStartAssertion(kCredentialId);

  EXPECT_TRUE(client_->DidFetchDeviceAuthorizationKeys());
  EXPECT_FALSE(client_->DidFetchTrustedVaultKeys());
  EXPECT_NE(GetLastJavaScriptCall().find(kDeferToRendererJsCall),
            std::u16string::npos);
}

// Tests that deferring a pending assertion request clears the credentials from
// the WebAuthn credentials delegate so stale passkey suggestions cannot later
// trigger a second extraction for the already-deferred request.
TEST_F(PasskeyTabHelperTest,
       DeferPendingRequestToRendererClearsDelegateCredentials) {
  SetUpWebFramesManagerAndWebFrame(GURL(kOriginURL));
  SetUpIOSPasswordManagerDriver();
  SetUpChildFrameRegistrarAndRegisterFrame(web::kMainFakeFrameId,
                                           kMainRemoteFrameId);
  sync_pb::WebauthnCredentialSpecifics passkey = AddValidPasskey();

  IOSWebAuthnCredentialsDelegate* delegate =
      IOSWebAuthnCredentialsDelegateFactory::GetFactory(&fake_web_state_)
          ->GetDelegateForFrameId(web::kMainFakeFrameId);

  AssertionRequestParams params = BuildTestAssertionRequestParams(
      /*allow_credentials=*/{}, device::UserVerificationRequirement::kPreferred,
      kFakeRequestId, web::kMainFakeFrameId, kMainRemoteFrameId);
  passkey_tab_helper()->HandleGetRequestedEvent(std::move(params));
  ASSERT_TRUE(delegate->GetPasskeys().has_value());
  EXPECT_TRUE(passkey_tab_helper()
                  ->ShouldPerformUserVerification(kFakeRequestId)
                  .has_value());

  passkey_tab_helper()->DeferPendingRequestToRenderer(kFakeRequestId);
  EXPECT_NE(GetLastJavaScriptCall().find(kDeferToRendererJsCall),
            std::u16string::npos);
  EXPECT_FALSE(passkey_tab_helper()
                   ->ShouldPerformUserVerification(kFakeRequestId)
                   .has_value());

  auto passkeys_after = delegate->GetPasskeys();
  ASSERT_FALSE(passkeys_after.has_value());
  EXPECT_EQ(passkeys_after.error(),
            password_manager::WebAuthnCredentialsDelegate::
                PasskeysUnavailableReason::kNotReceived);

  // Selecting a passkey via the cleared delegate should be a no-op rather than
  // calling StartPasskeyAssertion for the deferred request.
  delegate->SelectPasskey(base::Base64Encode(passkey.credential_id()),
                          base::DoNothing());
  EXPECT_FALSE(delegate->HasPendingPasskeySelection());
  EXPECT_FALSE(client_->DidFetchTrustedVaultKeys());
}

// Tests that deferring an older assertion request does not clear credentials
// populated by a newer request on the same WebAuthn credentials delegate.
TEST_F(PasskeyTabHelperTest,
       DeferPendingRequestToRendererDoesNotClearNewerRequest) {
  SetUpWebFramesManagerAndWebFrame(GURL(kOriginURL));
  SetUpIOSPasswordManagerDriver();
  SetUpChildFrameRegistrarAndRegisterFrame(web::kMainFakeFrameId,
                                           kMainRemoteFrameId);
  sync_pb::WebauthnCredentialSpecifics passkey = AddValidPasskey();

  IOSWebAuthnCredentialsDelegate* delegate =
      IOSWebAuthnCredentialsDelegateFactory::GetFactory(&fake_web_state_)
          ->GetDelegateForFrameId(web::kMainFakeFrameId);

  constexpr char kNewerRequestId[] = "newer_request_id";
  passkey_tab_helper()->HandleGetRequestedEvent(BuildTestAssertionRequestParams(
      /*allow_credentials=*/{}, device::UserVerificationRequirement::kPreferred,
      kFakeRequestId, web::kMainFakeFrameId, kMainRemoteFrameId));
  passkey_tab_helper()->HandleGetRequestedEvent(BuildTestAssertionRequestParams(
      /*allow_credentials=*/{}, device::UserVerificationRequirement::kPreferred,
      kNewerRequestId, web::kMainFakeFrameId, kMainRemoteFrameId));

  passkey_tab_helper()->DeferPendingRequestToRenderer(kFakeRequestId);
  EXPECT_FALSE(passkey_tab_helper()
                   ->ShouldPerformUserVerification(kFakeRequestId)
                   .has_value());
  EXPECT_TRUE(passkey_tab_helper()
                  ->ShouldPerformUserVerification(kNewerRequestId)
                  .has_value());

  // The delegate must still hold credentials for the newer request.
  auto passkeys_after = delegate->GetPasskeys();
  ASSERT_TRUE(passkeys_after.has_value());
  EXPECT_EQ(passkeys_after.value()->size(), 1u);

  delegate->SelectPasskey(base::Base64Encode(passkey.credential_id()),
                          base::DoNothing());
  EXPECT_TRUE(client_->DidFetchTrustedVaultKeys());
  EXPECT_NE(GetLastJavaScriptCall().find(kResolveAssertionRequestJsCall),
            std::u16string::npos);
}

// Tests that HandleCancelRequestEvent cleans up pending assertion state and
// clears credentials from the WebAuthn credentials delegate.
TEST_F(PasskeyTabHelperTest, HandleCancelRequestEventClearsRequestAndDelegate) {
  SetUpWebFramesManagerAndWebFrame(GURL(kOriginURL));
  SetUpIOSPasswordManagerDriver();
  SetUpChildFrameRegistrarAndRegisterFrame(web::kMainFakeFrameId,
                                           kMainRemoteFrameId);
  sync_pb::WebauthnCredentialSpecifics passkey = AddValidPasskey();

  IOSWebAuthnCredentialsDelegate* delegate =
      IOSWebAuthnCredentialsDelegateFactory::GetFactory(&fake_web_state_)
          ->GetDelegateForFrameId(web::kMainFakeFrameId);

  AssertionRequestParams params = BuildTestAssertionRequestParams(
      /*allow_credentials=*/{}, device::UserVerificationRequirement::kPreferred,
      kFakeRequestId, web::kMainFakeFrameId, kMainRemoteFrameId);
  passkey_tab_helper()->HandleGetRequestedEvent(std::move(params));
  ASSERT_TRUE(delegate->GetPasskeys().has_value());
  ASSERT_TRUE(passkey_tab_helper()
                  ->ShouldPerformUserVerification(kFakeRequestId)
                  .has_value());

  passkey_tab_helper()->HandleCancelRequestEvent(
      {web::kMainFakeFrameId, kFakeRequestId});
  EXPECT_FALSE(passkey_tab_helper()
                   ->ShouldPerformUserVerification(kFakeRequestId)
                   .has_value());

  auto passkeys_after = delegate->GetPasskeys();
  ASSERT_FALSE(passkeys_after.has_value());
  EXPECT_EQ(passkeys_after.error(),
            password_manager::WebAuthnCredentialsDelegate::
                PasskeysUnavailableReason::kNotReceived);

  delegate->SelectPasskey(base::Base64Encode(passkey.credential_id()),
                          base::DoNothing());
  EXPECT_FALSE(delegate->HasPendingPasskeySelection());
  EXPECT_FALSE(client_->DidFetchTrustedVaultKeys());
}

// Tests that rejecting a pending assertion request clears credentials from the
// WebAuthn credentials delegate.
TEST_F(PasskeyTabHelperTest, RejectPendingRequestClearsDelegateCredentials) {
  SetUpWebFramesManagerAndWebFrame(GURL(kOriginURL));
  SetUpIOSPasswordManagerDriver();
  SetUpChildFrameRegistrarAndRegisterFrame(web::kMainFakeFrameId,
                                           kMainRemoteFrameId);
  sync_pb::WebauthnCredentialSpecifics passkey = AddValidPasskey();

  IOSWebAuthnCredentialsDelegate* delegate =
      IOSWebAuthnCredentialsDelegateFactory::GetFactory(&fake_web_state_)
          ->GetDelegateForFrameId(web::kMainFakeFrameId);

  AssertionRequestParams params = BuildTestAssertionRequestParams(
      /*allow_credentials=*/{}, device::UserVerificationRequirement::kPreferred,
      kFakeRequestId, web::kMainFakeFrameId, kMainRemoteFrameId);
  passkey_tab_helper()->HandleGetRequestedEvent(std::move(params));
  ASSERT_TRUE(delegate->GetPasskeys().has_value());

  passkey_tab_helper()->RejectPendingRequest(kFakeRequestId);
  EXPECT_FALSE(passkey_tab_helper()
                   ->ShouldPerformUserVerification(kFakeRequestId)
                   .has_value());

  auto passkeys_after = delegate->GetPasskeys();
  ASSERT_FALSE(passkeys_after.has_value());
  EXPECT_EQ(passkeys_after.error(),
            password_manager::WebAuthnCredentialsDelegate::
                PasskeysUnavailableReason::kNotReceived);

  delegate->SelectPasskey(base::Base64Encode(passkey.credential_id()),
                          base::DoNothing());
  EXPECT_FALSE(delegate->HasPendingPasskeySelection());
  EXPECT_FALSE(client_->DidFetchTrustedVaultKeys());
}

// Tests that ClearCredentialsForRequest ignores an empty request ID even after
// SelectPasskey has cleared `passkey_request_id_`.
TEST_F(PasskeyTabHelperTest, ClearCredentialsForRequestIgnoresEmptyRequestId) {
  SetUpWebFramesManagerAndWebFrame(GURL(kOriginURL));
  SetUpIOSPasswordManagerDriver();
  SetUpChildFrameRegistrarAndRegisterFrame(web::kMainFakeFrameId,
                                           kMainRemoteFrameId);
  sync_pb::WebauthnCredentialSpecifics passkey = AddValidPasskey();

  IOSWebAuthnCredentialsDelegate* delegate =
      IOSWebAuthnCredentialsDelegateFactory::GetFactory(&fake_web_state_)
          ->GetDelegateForFrameId(web::kMainFakeFrameId);

  AssertionRequestParams params = BuildTestAssertionRequestParams(
      /*allow_credentials=*/{}, device::UserVerificationRequirement::kPreferred,
      kFakeRequestId, web::kMainFakeFrameId, kMainRemoteFrameId);
  passkey_tab_helper()->HandleGetRequestedEvent(std::move(params));
  ASSERT_TRUE(delegate->GetPasskeys().has_value());

  delegate->SelectPasskey(base::Base64Encode(passkey.credential_id()),
                          base::DoNothing());
  ASSERT_TRUE(delegate->HasPendingPasskeySelection());

  delegate->ClearCredentialsForRequest("");
  EXPECT_TRUE(delegate->HasPendingPasskeySelection());
  EXPECT_TRUE(delegate->GetPasskeys().has_value());
}

// Tests that HandleCancelRequestEvent removes a request queued while waiting
// for its WebFrame so it is not processed once the frame becomes available.
TEST_F(PasskeyTabHelperTest,
       HandleCancelRequestEventClearsQueuedRequestForWebFrame) {
  web::FakeWebFramesManager* frames_manager_ptr =
      SetUpWebFramesManagerWithoutFrame();
  SetUpIOSPasswordManagerDriver();
  SetUpChildFrameRegistrarAndRegisterFrame(web::kMainFakeFrameId,
                                           kMainRemoteFrameId);
  AddValidPasskey();

  AssertionRequestParams params = BuildTestAssertionRequestParams(
      /*allow_credentials=*/{}, device::UserVerificationRequirement::kPreferred,
      kFakeRequestId, web::kMainFakeFrameId, kMainRemoteFrameId);
  passkey_tab_helper()->HandleGetRequestedEvent(std::move(params));
  passkey_tab_helper()->HandleCancelRequestEvent(
      {web::kMainFakeFrameId, kFakeRequestId});

  // Making the frame available afterward should not process the cancelled
  // request.
  auto frame = web::FakeWebFrame::CreateMainWebFrame(GURL(kOriginURL));
  frame->set_browser_state(&fake_browser_state_);
  frames_manager_ptr->AddWebFrame(std::move(frame));
  EXPECT_FALSE(client_->DidShowSuggestionBottomSheet());
  EXPECT_FALSE(passkey_tab_helper()
                   ->ShouldPerformUserVerification(kFakeRequestId)
                   .has_value());
}

// Tests that `HandleCancelRequestEvent()` removes pending request state before
// notifying `IOSPasskeyClient::CancelPasskeyRequest()`, so reentrant
// `RejectPendingRequest()` calls from synchronous UI dismissal are no-ops.
TEST_F(PasskeyTabHelperTest,
       HandleCancelRequestEventErasesRequestBeforeNotifyingClient) {
  SetUpWebFramesManagerAndWebFrame(GURL(kOriginURL));

  RegistrationRequestParams params = BuildRegistrationRequestParams({});
  std::string request_id = params.RequestId();
  passkey_tab_helper()->HandleCreateRequestedEvent(std::move(params));
  ASSERT_TRUE(passkey_tab_helper()
                  ->ShouldPerformUserVerification(request_id)
                  .has_value());

  bool cancel_callback_called = false;
  client_->SetCancelPasskeyRequestCallback(base::BindLambdaForTesting(
      [this, &cancel_callback_called,
       request_id](IOSPasskeyClient::RequestInfo request_info) {
        cancel_callback_called = true;
        EXPECT_FALSE(passkey_tab_helper()
                         ->ShouldPerformUserVerification(request_id)
                         .has_value());
        // Simulate synchronous coordinator `-stop` calling
        // `RejectPendingRequest()` inside `CancelPasskeyRequest()`.
        passkey_tab_helper()->RejectPendingRequest(request_info.request_id);
      }));

  passkey_tab_helper()->HandleCancelRequestEvent(
      {web::kMainFakeFrameId, request_id});
  client_->SetCancelPasskeyRequestCallback({});

  EXPECT_TRUE(cancel_callback_called);
  EXPECT_TRUE(GetLastJavaScriptCall().empty());
}

// Tests that conditional passkeys arriving before autofill display record false
// for `PasswordManager.PasskeysArrivedAfterAutofillDisplay`.
TEST_F(PasskeyTabHelperTest,
       ConditionalPasskeysArrivedBeforeAutofillDisplayLogsFalse) {
  SetUpWebFramesManagerAndWebFrame(GURL(kOriginURL));
  SetUpIOSPasswordManagerDriver();
  SetUpChildFrameRegistrarAndRegisterFrame(web::kMainFakeFrameId,
                                           kMainRemoteFrameId);
  AddValidPasskey();

  AssertionRequestParams params = BuildTestAssertionRequestParams(
      /*allow_credentials=*/{}, device::UserVerificationRequirement::kPreferred,
      kFakeRequestId, web::kMainFakeFrameId, kMainRemoteFrameId,
      PasskeyRequestParams::RequestType::kConditionalGet);
  passkey_tab_helper()->HandleGetRequestedEvent(std::move(params));

  histogram_tester_.ExpectUniqueSample(
      "PasswordManager.PasskeysArrivedAfterAutofillDisplay", false, 1);
}

// Tests that conditional passkeys arriving after autofill display record true
// for `PasswordManager.PasskeysArrivedAfterAutofillDisplay`.
TEST_F(PasskeyTabHelperTest,
       ConditionalPasskeysArrivedAfterAutofillDisplayLogsTrue) {
  SetUpWebFramesManagerAndWebFrame(GURL(kOriginURL));
  SetUpIOSPasswordManagerDriver();
  SetUpChildFrameRegistrarAndRegisterFrame(web::kMainFakeFrameId,
                                           kMainRemoteFrameId);
  AddValidPasskey();

  IOSWebAuthnCredentialsDelegate* delegate =
      IOSWebAuthnCredentialsDelegateFactory::GetFactory(&fake_web_state_)
          ->GetDelegateForFrameId(web::kMainFakeFrameId);
  delegate->NotifyForPasskeysDisplay();

  AssertionRequestParams params = BuildTestAssertionRequestParams(
      /*allow_credentials=*/{}, device::UserVerificationRequirement::kPreferred,
      kFakeRequestId, web::kMainFakeFrameId, kMainRemoteFrameId,
      PasskeyRequestParams::RequestType::kConditionalGet);
  passkey_tab_helper()->HandleGetRequestedEvent(std::move(params));

  histogram_tester_.ExpectUniqueSample(
      "PasswordManager.PasskeysArrivedAfterAutofillDisplay", true, 1);
}

// Tests that modal passkey requests do not record
// `PasswordManager.PasskeysArrivedAfterAutofillDisplay`.
TEST_F(PasskeyTabHelperTest,
       ModalPasskeyRequestDoesNotLogPasskeysArrivedAfterAutofillDisplay) {
  SetUpWebFramesManagerAndWebFrame(GURL(kOriginURL));
  SetUpIOSPasswordManagerDriver();
  SetUpChildFrameRegistrarAndRegisterFrame(web::kMainFakeFrameId,
                                           kMainRemoteFrameId);
  AddValidPasskey();

  IOSWebAuthnCredentialsDelegate* delegate =
      IOSWebAuthnCredentialsDelegateFactory::GetFactory(&fake_web_state_)
          ->GetDelegateForFrameId(web::kMainFakeFrameId);
  delegate->NotifyForPasskeysDisplay();

  AssertionRequestParams params = BuildTestAssertionRequestParams(
      /*allow_credentials=*/{}, device::UserVerificationRequirement::kPreferred,
      kFakeRequestId, web::kMainFakeFrameId, kMainRemoteFrameId,
      PasskeyRequestParams::RequestType::kModal);
  passkey_tab_helper()->HandleGetRequestedEvent(std::move(params));

  histogram_tester_.ExpectTotalCount(
      "PasswordManager.PasskeysArrivedAfterAutofillDisplay", 0);
}

// Tests that device authorization keys aren't fetched for passkeys in the
// `encrypted` format.
TEST_F(PasskeyTabHelperTest,
       EncryptedPasskeyAssertionDoesNotFetchDeviceAuthorizationKeys) {
  sync_pb::WebauthnCredentialSpecifics passkey = AddValidPasskey();
  base::test::ScopedFeatureList feature_list{
      features::kDeviceAuthorizationPasskeyDecryption};

  HandleGetRequestAndStartAssertion(passkey.credential_id());

  EXPECT_FALSE(client_->DidFetchDeviceAuthorizationKeys());
  EXPECT_TRUE(client_->DidFetchTrustedVaultKeys());
  EXPECT_NE(GetLastJavaScriptCall().find(kResolveAssertionRequestJsCall),
            std::u16string::npos);
}

// Tests that in-browser modal passkey creation logs kCreateResolvedGpm to both
// the base and .Modal ContentAreaEvent histograms.
TEST_F(PasskeyTabHelperTest, ModalPasskeyCreationLogsCreateResolvedGpm) {
  SetUpWebFramesManagerAndWebFrame(GURL(kOriginURL));
  SetUpIOSPasswordManagerDriver();

  IOSPasskeyClient::RequestInfo request_info(web::kMainFakeFrameId,
                                             kFakeRequestId);
  device::PublicKeyCredentialRpEntity rp_entity(kRpId);
  PasskeyRequestParams request_params(
      std::move(request_info), std::move(rp_entity), /*challenge=*/{},
      device::UserVerificationRequirement::kPreferred,
      PasskeyRequestParams::RequestType::kModal, PasskeyExtensionData());
  device::PublicKeyCredentialUserEntity user_entity({1, 2, 3}, kUsername,
                                                    kUserDisplayName);
  RegistrationRequestParams params(
      std::move(request_params), std::move(user_entity),
      /*exclude_credentials=*/{}, device::CoseAlgorithmIdentifier::kEs256);
  passkey_tab_helper()->HandleCreateRequestedEvent(std::move(params));
  ASSERT_TRUE(client_->DidShowCreationBottomSheet());

  base::HistogramTester histogram_tester;
  passkey_tab_helper()->StartPasskeyCreation(kFakeRequestId,
                                             /*did_complete_uv=*/true);

  histogram_tester.ExpectUniqueSample(
      kWebAuthenticationIOSContentAreaEventHistogram,
      static_cast<int>(kCreateResolvedGpm), 1);
  histogram_tester.ExpectUniqueSample(
      kWebAuthenticationIOSContentAreaEventModalHistogram,
      static_cast<int>(kCreateResolvedGpm), 1);
  histogram_tester.ExpectTotalCount(
      kWebAuthenticationIOSContentAreaEventConditionalHistogram, 0);
}

// Tests that in-browser conditional passkey creation logs kCreateResolvedGpm
// to both the base and .Conditional ContentAreaEvent histograms.
TEST_F(PasskeyTabHelperTest, ConditionalPasskeyCreationLogsCreateResolvedGpm) {
  passkey_tab_helper()->RecordPasswordLogin(
      kUsername, url::Origin::Create(GURL(kOriginURL)));
  SetUpWebFramesManagerAndWebFrame(GURL(kOriginURL));
  SetUpIOSPasswordManagerDriver();

  password_manager::PasswordForm form;
  form.username_value = kUsername16;
  form.url = GURL(kOriginURL);
  form.date_last_used = base::Time::Now();
  base::test::TestFuture<void> add_login_future;
  test_password_store_->AddLogin(password_manager::FromPasswordForm(form),
                                 add_login_future.GetCallback());
  ASSERT_TRUE(add_login_future.Wait());

  IOSPasskeyClient::RequestInfo request_info(web::kMainFakeFrameId,
                                             kFakeRequestId);
  device::PublicKeyCredentialRpEntity rp_entity(kRpId);
  PasskeyRequestParams request_params(
      std::move(request_info), std::move(rp_entity), /*challenge=*/{},
      device::UserVerificationRequirement::kPreferred,
      PasskeyRequestParams::RequestType::kConditionalCreate,
      PasskeyExtensionData());
  device::PublicKeyCredentialUserEntity user_entity({1, 2, 3}, kUsername,
                                                    kUserDisplayName);
  RegistrationRequestParams params(
      std::move(request_params), std::move(user_entity),
      /*exclude_credentials=*/{}, device::CoseAlgorithmIdentifier::kEs256);

  base::HistogramTester histogram_tester;
  passkey_tab_helper()->HandleCreateRequestedEvent(std::move(params));
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return GetLastJavaScriptCall().find(u"resolveAttestationRequest") !=
           std::u16string::npos;
  }));

  histogram_tester.ExpectUniqueSample(
      kWebAuthenticationIOSContentAreaEventHistogram,
      static_cast<int>(kCreateResolvedGpm), 1);
  histogram_tester.ExpectUniqueSample(
      kWebAuthenticationIOSContentAreaEventConditionalHistogram,
      static_cast<int>(kCreateResolvedGpm), 1);
  histogram_tester.ExpectTotalCount(
      kWebAuthenticationIOSContentAreaEventModalHistogram, 0);
}

// Tests that in-browser conditional passkey assertion logs kGetResolvedGpm to
// both the base and .Conditional ContentAreaEvent histograms.
TEST_F(PasskeyTabHelperTest, ConditionalPasskeyAssertionLogsGetResolvedGpm) {
  SetUpWebFramesManagerAndWebFrame(GURL(kOriginURL));
  SetUpIOSPasswordManagerDriver();
  SetUpChildFrameRegistrarAndRegisterFrame(web::kMainFakeFrameId,
                                           kMainRemoteFrameId);
  sync_pb::WebauthnCredentialSpecifics passkey = AddValidPasskey();

  std::optional<base::UnguessableToken> deserialized =
      autofill::DeserializeJavaScriptFrameId(kMainRemoteFrameId);
  ASSERT_TRUE(deserialized.has_value());
  IOSPasskeyClient::RequestInfo request_info(
      web::kMainFakeFrameId, kFakeRequestId,
      autofill::RemoteFrameToken(*deserialized));
  PasskeyRequestParams request_params(
      std::move(request_info), device::PublicKeyCredentialRpEntity(kRpId),
      /*challenge=*/{}, device::UserVerificationRequirement::kPreferred,
      PasskeyRequestParams::RequestType::kConditionalGet,
      PasskeyExtensionData());
  passkey_tab_helper()->HandleGetRequestedEvent(
      AssertionRequestParams(std::move(request_params),
                             /*allow_credentials=*/{}));

  base::HistogramTester histogram_tester;
  passkey_tab_helper()->StartPasskeyAssertion(kFakeRequestId,
                                              passkey.credential_id(),
                                              /*did_complete_uv=*/false);

  histogram_tester.ExpectUniqueSample(
      kWebAuthenticationIOSContentAreaEventHistogram,
      static_cast<int>(kGetResolvedGpm), 1);
  histogram_tester.ExpectUniqueSample(
      kWebAuthenticationIOSContentAreaEventConditionalHistogram,
      static_cast<int>(kGetResolvedGpm), 1);
  histogram_tester.ExpectTotalCount(
      kWebAuthenticationIOSContentAreaEventModalHistogram, 0);
}

// Tests that ScriptMessageReceived routes cleanupRequest to request cleanup
// without logging kCancelRequested, while cancelRequest logs kCancelRequested
// to both the base histogram and the matching mediation variant.
TEST_F(PasskeyTabHelperTest,
       ScriptMessageCleanupRequestDoesNotLogCancelRequested) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {kIOSPasskeyModalLoginWithShim, kIOSPasskeyConditionalLoginWithShim}, {});
  SetUpWebFramesManagerAndWebFrame(GURL(kOriginURL));
  SetUpIOSPasswordManagerDriver();
  SetUpChildFrameRegistrarAndRegisterFrame(web::kMainFakeFrameId,
                                           kMainRemoteFrameId);
  AddValidPasskey();

  AssertionRequestParams params = BuildTestAssertionRequestParams(
      /*allow_credentials=*/{}, device::UserVerificationRequirement::kPreferred,
      kFakeRequestId, web::kMainFakeFrameId, kMainRemoteFrameId);
  passkey_tab_helper()->HandleGetRequestedEvent(std::move(params));
  ASSERT_TRUE(passkey_tab_helper()
                  ->ShouldPerformUserVerification(kFakeRequestId)
                  .has_value());

  base::HistogramTester histogram_tester;
  base::DictValue cleanup_body;
  cleanup_body.Set("event", "cleanupRequest");
  cleanup_body.Set("frameId", web::kMainFakeFrameId);
  cleanup_body.Set("requestId", kFakeRequestId);
  cleanup_body.Set("isConditional", true);
  DispatchScriptMessage(std::move(cleanup_body));

  // Pending request should be cleaned up without logging kCancelRequested.
  EXPECT_FALSE(passkey_tab_helper()
                   ->ShouldPerformUserVerification(kFakeRequestId)
                   .has_value());
  histogram_tester.ExpectTotalCount(
      kWebAuthenticationIOSContentAreaEventHistogram, 0);
  histogram_tester.ExpectTotalCount(
      kWebAuthenticationIOSContentAreaEventModalHistogram, 0);
  histogram_tester.ExpectTotalCount(
      kWebAuthenticationIOSContentAreaEventConditionalHistogram, 0);

  // Now dispatch a real cancelRequest (from AbortSignal) with isConditional.
  base::DictValue cancel_body;
  cancel_body.Set("event", "cancelRequest");
  cancel_body.Set("frameId", web::kMainFakeFrameId);
  cancel_body.Set("requestId", "other_request_id");
  cancel_body.Set("isConditional", true);
  DispatchScriptMessage(std::move(cancel_body));

  histogram_tester.ExpectUniqueSample(
      kWebAuthenticationIOSContentAreaEventHistogram,
      static_cast<int>(kCancelRequested), 1);
  histogram_tester.ExpectUniqueSample(
      kWebAuthenticationIOSContentAreaEventConditionalHistogram,
      static_cast<int>(kCancelRequested), 1);
  histogram_tester.ExpectTotalCount(
      kWebAuthenticationIOSContentAreaEventModalHistogram, 0);
}

// Tests that ScriptMessageReceived logs mediation-less Signal API events only
// to the base histogram and passthrough log*Request events to the matching
// mediation variant.
TEST_F(PasskeyTabHelperTest, ScriptMessageLogsMediationVariantsCorrectly) {
  base::HistogramTester histogram_tester;

  base::DictValue modal_get_body;
  modal_get_body.Set("event", "logGetRequest");
  modal_get_body.Set("isConditional", false);
  DispatchScriptMessage(std::move(modal_get_body));

  base::DictValue conditional_create_body;
  conditional_create_body.Set("event", "logCreateRequest");
  conditional_create_body.Set("isConditional", true);
  DispatchScriptMessage(std::move(conditional_create_body));

  base::DictValue signal_body;
  signal_body.Set("event", "signalUnknownCredential");
  DispatchScriptMessage(std::move(signal_body));

  histogram_tester.ExpectTotalCount(
      kWebAuthenticationIOSContentAreaEventHistogram, 3);
  histogram_tester.ExpectUniqueSample(
      kWebAuthenticationIOSContentAreaEventModalHistogram,
      static_cast<int>(kGetRequested), 1);
  histogram_tester.ExpectUniqueSample(
      kWebAuthenticationIOSContentAreaEventConditionalHistogram,
      static_cast<int>(kCreateRequested), 1);
}

// Tests that a passkey assertion request defers to the renderer when the page
// has a TLS certificate error.
TEST_F(PasskeyTabHelperTest, HandleGetRequestedEventDefersOnCertError) {
  SetUpWebFramesManagerAndWebFrame(GURL(kOriginURL));
  SetCertError(net::CERT_STATUS_AUTHORITY_INVALID);
  SetUpIOSPasswordManagerDriver();
  SetUpChildFrameRegistrarAndRegisterFrame(web::kMainFakeFrameId,
                                           kMainRemoteFrameId);

  passkey_tab_helper()->HandleGetRequestedEvent(BuildTestAssertionRequestParams(
      /*allow_credentials=*/{}, device::UserVerificationRequirement::kPreferred,
      kFakeRequestId, web::kMainFakeFrameId, kMainRemoteFrameId));

  EXPECT_FALSE(client_->DidShowSuggestionBottomSheet());
  EXPECT_NE(GetLastJavaScriptCall().find(kDeferToRendererJsCall),
            std::u16string::npos);
}

// Tests that a passkey registration request defers to the renderer when the
// page has a TLS certificate error.
TEST_F(PasskeyTabHelperTest, HandleCreateRequestedEventDefersOnCertError) {
  SetUpWebFramesManagerAndWebFrame(GURL(kOriginURL));
  SetCertError(net::CERT_STATUS_AUTHORITY_INVALID);
  SetUpIOSPasswordManagerDriver();

  passkey_tab_helper()->HandleCreateRequestedEvent(
      BuildRegistrationRequestParams({}));

  EXPECT_FALSE(client_->DidShowCreationBottomSheet());
  EXPECT_NE(GetLastJavaScriptCall().find(kDeferToRendererJsCall),
            std::u16string::npos);
}

// Tests that `HandleSignalUnknownCredentialEvent` ignores requests when the
// page has a TLS certificate error.
TEST_F(PasskeyTabHelperTest,
       HandleSignalUnknownCredentialEventIgnoresCertError) {
  SetUpWebFramesManagerAndWebFrame(GURL(kOriginURL));
  SetCertError(net::CERT_STATUS_AUTHORITY_INVALID);

  sync_pb::WebauthnCredentialSpecifics passkey = GetTestPasskey(kCredentialId);
  static_cast<TestPasskeyModel*>(passkey_model_.get())
      ->AddNewPasskeyForTesting(passkey);

  SignalUnknownCredentialParams params{kRpId, AsByteVector(kCredentialId)};
  passkey_tab_helper()->HandleSignalUnknownCredentialEvent(
      url::Origin::Create(GURL(kOriginURL)), std::move(params));

  EXPECT_FALSE(GetPasskey(kCredentialId).hidden());
}

// Tests that `HandleSignalCurrentUserDetailsEvent` ignores requests when the
// page has a TLS certificate error.
TEST_F(PasskeyTabHelperTest,
       HandleSignalCurrentUserDetailsEventIgnoresCertError) {
  SetUpWebFramesManagerAndWebFrame(GURL(kOriginURL));
  SetCertError(net::CERT_STATUS_AUTHORITY_INVALID);

  sync_pb::WebauthnCredentialSpecifics passkey = GetTestPasskey(kCredentialId);
  static_cast<TestPasskeyModel*>(passkey_model_.get())
      ->AddNewPasskeyForTesting(passkey);

  const std::vector<uint8_t> user_id(passkey.user_id().begin(),
                                     passkey.user_id().end());
  SignalCurrentUserDetailsParams params{kRpId, user_id, "newname@example.com",
                                        "New Display Name"};
  passkey_tab_helper()->HandleSignalCurrentUserDetailsEvent(
      url::Origin::Create(GURL(kOriginURL)), std::move(params));

  sync_pb::WebauthnCredentialSpecifics unchanged_passkey =
      GetPasskey(kCredentialId);
  EXPECT_NE(unchanged_passkey.user_name(), "newname@example.com");
  EXPECT_NE(unchanged_passkey.user_display_name(), "New Display Name");
}

// Tests that `HandleSignalAllAcceptedCredentialsEvent` ignores requests when
// the page has a TLS certificate error.
TEST_F(PasskeyTabHelperTest,
       HandleSignalAllAcceptedCredentialsEventIgnoresCertError) {
  SetUpWebFramesManagerAndWebFrame(GURL(kOriginURL));
  SetCertError(net::CERT_STATUS_AUTHORITY_INVALID);

  sync_pb::WebauthnCredentialSpecifics passkey = GetTestPasskey(kCredentialId);
  static_cast<TestPasskeyModel*>(passkey_model_.get())
      ->AddNewPasskeyForTesting(passkey);

  const std::vector<uint8_t> user_id(passkey.user_id().begin(),
                                     passkey.user_id().end());
  SignalAllAcceptedCredentialsParams params{kRpId, user_id, {}};
  passkey_tab_helper()->HandleSignalAllAcceptedCredentialsEvent(
      url::Origin::Create(GURL(kOriginURL)), std::move(params));

  EXPECT_FALSE(GetPasskey(kCredentialId).hidden());
}

// Tests that a passkey assertion request defers to the renderer when the
// visible navigation item has `SECURITY_STYLE_UNKNOWN`.
TEST_F(PasskeyTabHelperTest,
       HandleGetRequestedEventDefersOnUnknownSecurityStyle) {
  SetUpWebFramesManagerAndWebFrame(GURL(kOriginURL));
  SetUpIOSPasswordManagerDriver();
  SetUpChildFrameRegistrarAndRegisterFrame(web::kMainFakeFrameId,
                                           kMainRemoteFrameId);

  web::NavigationItem* item =
      fake_web_state_.GetNavigationManager()->GetVisibleItem();
  ASSERT_TRUE(item);
  item->GetSSL().security_style = web::SECURITY_STYLE_UNKNOWN;

  passkey_tab_helper()->HandleGetRequestedEvent(BuildTestAssertionRequestParams(
      /*allow_credentials=*/{}, device::UserVerificationRequirement::kPreferred,
      kFakeRequestId, web::kMainFakeFrameId, kMainRemoteFrameId));

  EXPECT_FALSE(client_->DidShowSuggestionBottomSheet());
  EXPECT_NE(GetLastJavaScriptCall().find(kDeferToRendererJsCall),
            std::u16string::npos);
}

// Tests that non-cryptographic `http://localhost` is allowed to make WebAuthn
// requests.
TEST_F(PasskeyTabHelperTest, LocalhostHttpAllowed) {
  const GURL http_localhost_url("http://localhost:8080");
  SetUpWebFramesManagerAndWebFrame(http_localhost_url);
  SetUpIOSPasswordManagerDriver();
  SetUpChildFrameRegistrarAndRegisterFrame(web::kMainFakeFrameId,
                                           kMainRemoteFrameId);

  IOSPasskeyClient::RequestInfo request_info(
      web::kMainFakeFrameId, kFakeRequestId,
      autofill::RemoteFrameToken(
          *autofill::DeserializeJavaScriptFrameId(kMainRemoteFrameId)));
  PasskeyRequestParams request_params(
      std::move(request_info), device::PublicKeyCredentialRpEntity("localhost"),
      /*challenge=*/{}, device::UserVerificationRequirement::kPreferred,
      PasskeyRequestParams::RequestType::kModal, PasskeyExtensionData());
  passkey_tab_helper()->HandleGetRequestedEvent(AssertionRequestParams(
      std::move(request_params), /*allow_credentials=*/{}));
  EXPECT_TRUE(client_->DidShowSuggestionBottomSheet());
}

// Tests that `https://localhost` is allowed even with a self-signed certificate
// error.
TEST_F(PasskeyTabHelperTest, LocalhostHttpsAllowedWithCertError) {
  const GURL https_localhost_url("https://localhost:8443");
  SetUpWebFramesManagerAndWebFrame(https_localhost_url);
  SetCertError(net::CERT_STATUS_AUTHORITY_INVALID);
  SetUpIOSPasswordManagerDriver();
  SetUpChildFrameRegistrarAndRegisterFrame(web::kMainFakeFrameId,
                                           kMainRemoteFrameId);

  IOSPasskeyClient::RequestInfo request_info(
      web::kMainFakeFrameId, kFakeRequestId,
      autofill::RemoteFrameToken(
          *autofill::DeserializeJavaScriptFrameId(kMainRemoteFrameId)));
  PasskeyRequestParams request_params(
      std::move(request_info), device::PublicKeyCredentialRpEntity("localhost"),
      /*challenge=*/{}, device::UserVerificationRequirement::kPreferred,
      PasskeyRequestParams::RequestType::kModal, PasskeyExtensionData());
  passkey_tab_helper()->HandleGetRequestedEvent(AssertionRequestParams(
      std::move(request_params), /*allow_credentials=*/{}));
  EXPECT_TRUE(client_->DidShowSuggestionBottomSheet());
}

// Tests that a localhost iframe embedded in a top-level page with a TLS
// certificate error defers to the renderer.
TEST_F(PasskeyTabHelperTest, LocalhostIframeInsideBrokenCertTopLevelDefers) {
  SetUpNavigationStateForWebState(&fake_web_state_, GURL(kOriginURL));
  SetCertError(net::CERT_STATUS_AUTHORITY_INVALID);
  web::ContentWorld passkey_world =
      PasskeyJavaScriptFeature::GetInstance()->GetSupportedContentWorld();
  auto frames_manager = std::make_unique<web::FakeWebFramesManager>();

  auto main_frame = web::FakeWebFrame::Create(
      web::kMainFakeFrameId, /*is_main_frame=*/true, GURL(kOriginURL));
  main_frame->set_browser_state(&fake_browser_state_);
  frames_manager->AddWebFrame(std::move(main_frame));

  auto sub_frame =
      web::FakeWebFrame::Create(web::kChildFakeFrameId, /*is_main_frame=*/false,
                                GURL("http://localhost:8080"));
  sub_frame->set_browser_state(&fake_browser_state_);
  web::FakeWebFrame* sub_frame_ptr = sub_frame.get();
  frames_manager->AddWebFrame(std::move(sub_frame));

  fake_web_state_.SetWebFramesManager(passkey_world, std::move(frames_manager));
  SetUpIOSPasswordManagerDriver();

  IOSPasskeyClient::RequestInfo request_info(web::kChildFakeFrameId,
                                             kFakeRequestId);
  PasskeyRequestParams request_params(
      std::move(request_info), device::PublicKeyCredentialRpEntity("localhost"),
      /*challenge=*/{}, device::UserVerificationRequirement::kPreferred,
      PasskeyRequestParams::RequestType::kModal, PasskeyExtensionData());
  passkey_tab_helper()->HandleCreateRequestedEvent(RegistrationRequestParams(
      std::move(request_params), device::PublicKeyCredentialUserEntity(), {},
      device::CoseAlgorithmIdentifier::kEs256));

  EXPECT_FALSE(client_->DidShowCreationBottomSheet());
  EXPECT_NE(sub_frame_ptr->GetLastJavaScriptCall().find(kDeferToRendererJsCall),
            std::u16string::npos);
}

// Tests that a localhost iframe embedded in a disallowed top-level IP origin
// (`http://127.0.0.1`) defers to the renderer.
TEST_F(PasskeyTabHelperTest, LocalhostIframeInsideDisallowedTopLevelDefers) {
  const GURL top_level_ip_url("http://127.0.0.1:8080");
  SetUpNavigationStateForWebState(&fake_web_state_, top_level_ip_url);
  web::ContentWorld passkey_world =
      PasskeyJavaScriptFeature::GetInstance()->GetSupportedContentWorld();
  auto frames_manager = std::make_unique<web::FakeWebFramesManager>();

  auto main_frame = web::FakeWebFrame::Create(
      web::kMainFakeFrameId, /*is_main_frame=*/true, top_level_ip_url);
  main_frame->set_browser_state(&fake_browser_state_);
  frames_manager->AddWebFrame(std::move(main_frame));

  auto sub_frame =
      web::FakeWebFrame::Create(web::kChildFakeFrameId, /*is_main_frame=*/false,
                                GURL("http://localhost:8080"));
  sub_frame->set_browser_state(&fake_browser_state_);
  web::FakeWebFrame* sub_frame_ptr = sub_frame.get();
  frames_manager->AddWebFrame(std::move(sub_frame));

  fake_web_state_.SetWebFramesManager(passkey_world, std::move(frames_manager));
  SetUpIOSPasswordManagerDriver();

  IOSPasskeyClient::RequestInfo request_info(web::kChildFakeFrameId,
                                             kFakeRequestId);
  PasskeyRequestParams request_params(
      std::move(request_info), device::PublicKeyCredentialRpEntity("localhost"),
      /*challenge=*/{}, device::UserVerificationRequirement::kPreferred,
      PasskeyRequestParams::RequestType::kModal, PasskeyExtensionData());
  passkey_tab_helper()->HandleCreateRequestedEvent(RegistrationRequestParams(
      std::move(request_params), device::PublicKeyCredentialUserEntity(), {},
      device::CoseAlgorithmIdentifier::kEs256));

  EXPECT_FALSE(client_->DidShowCreationBottomSheet());
  EXPECT_NE(sub_frame_ptr->GetLastJavaScriptCall().find(kDeferToRendererJsCall),
            std::u16string::npos);
}

// Tests that a subframe request defers to the renderer when the main frame has
// an opaque security origin, even if the WebState's committed URL is valid
// HTTPS.
TEST_F(PasskeyTabHelperTest, SubframeInsideOpaqueMainFrameDefers) {
  SetUpNavigationStateForWebState(&fake_web_state_, GURL(kOriginURL));
  web::ContentWorld passkey_world =
      PasskeyJavaScriptFeature::GetInstance()->GetSupportedContentWorld();
  auto frames_manager = std::make_unique<web::FakeWebFramesManager>();

  auto main_frame = web::FakeWebFrame::Create(
      web::kMainFakeFrameId, /*is_main_frame=*/true, url::Origin());
  main_frame->set_browser_state(&fake_browser_state_);
  frames_manager->AddWebFrame(std::move(main_frame));

  auto sub_frame = web::FakeWebFrame::Create(
      web::kChildFakeFrameId, /*is_main_frame=*/false, GURL(kOriginURL));
  sub_frame->set_browser_state(&fake_browser_state_);
  web::FakeWebFrame* sub_frame_ptr = sub_frame.get();
  frames_manager->AddWebFrame(std::move(sub_frame));

  fake_web_state_.SetWebFramesManager(passkey_world, std::move(frames_manager));

  passkey_tab_helper()->HandleCreateRequestedEvent(
      BuildRegistrationRequestParams(
          /*exclude_credentials=*/{},
          device::UserVerificationRequirement::kPreferred, kFakeRequestId,
          web::kChildFakeFrameId));

  EXPECT_FALSE(client_->DidShowCreationBottomSheet());
  EXPECT_NE(sub_frame_ptr->GetLastJavaScriptCall().find(kDeferToRendererJsCall),
            std::u16string::npos);
}

// Tests that `HandleSignalUnknownCredentialEvent` ignores requests when no main
// frame is available, even if the WebState's committed URL is valid HTTPS.
TEST_F(PasskeyTabHelperTest,
       HandleSignalUnknownCredentialEventIgnoresMissingMainFrame) {
  SetUpNavigationStateForWebState(&fake_web_state_, GURL(kOriginURL));
  SetUpWebFramesManagerWithoutFrame();

  passkey_model_->AddNewPasskeyForTesting(GetTestPasskey(kCredentialId));

  SignalUnknownCredentialParams params{kRpId, AsByteVector(kCredentialId)};
  passkey_tab_helper()->HandleSignalUnknownCredentialEvent(
      url::Origin::Create(GURL(kOriginURL)), std::move(params));

  EXPECT_FALSE(GetPasskey(kCredentialId).hidden());
}

// Tests that modal passkey creation with ES384 generates a P-384 key, resolves
// with algorithm -35, and that the created passkey can be asserted.
TEST_F(PasskeyTabHelperTest, CreateAndAssertP384Passkey) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({device::kWebAuthnGpmPasskeysP384Create,
                                 device::kWebAuthnGpmPasskeysP384Assert},
                                {});

  SetUpWebFramesManagerAndWebFrame(GURL(kOriginURL));
  SetUpIOSPasswordManagerDriver();
  SetUpChildFrameRegistrarAndRegisterFrame(web::kMainFakeFrameId,
                                           kMainRemoteFrameId);

  IOSPasskeyClient::RequestInfo request_info(web::kMainFakeFrameId,
                                             kFakeRequestId);
  PasskeyRequestParams request_params(
      std::move(request_info), device::PublicKeyCredentialRpEntity(kRpId),
      /*challenge=*/{1, 2, 3, 4},
      device::UserVerificationRequirement::kPreferred,
      PasskeyRequestParams::RequestType::kModal, PasskeyExtensionData());
  RegistrationRequestParams create_params(
      std::move(request_params),
      device::PublicKeyCredentialUserEntity({1, 2, 3}, kUsername,
                                            kUserDisplayName),
      /*exclude_credentials=*/{}, device::CoseAlgorithmIdentifier::kEs384);

  passkey_tab_helper()->HandleCreateRequestedEvent(std::move(create_params));
  ASSERT_TRUE(client_->DidShowCreationBottomSheet());

  passkey_tab_helper()->StartPasskeyCreation(kFakeRequestId,
                                             /*did_complete_uv=*/true);

  std::u16string js_call = GetLastJavaScriptCall();
  EXPECT_NE(js_call.find(kResolveAttestationRequestJsCall),
            std::u16string::npos);
  EXPECT_NE(js_call.find(u", -35, "), std::u16string::npos);

  const std::vector<sync_pb::WebauthnCredentialSpecifics> passkeys =
      passkey_model_->GetPasskeys(PasskeyModel::AnyRp(),
                                  PasskeyModel::ShadowedCredentials::kInclude);
  ASSERT_EQ(passkeys.size(), 1u);

  sync_pb::WebauthnCredentialSpecifics_Encrypted secrets;
  ASSERT_TRUE(passkey_model_utils::DecryptWebauthnCredentialSpecificsData(
      std::vector<uint8_t>(32u, 0), /*device_authorization_key=*/{},
      passkeys[0], &secrets));
  std::optional<crypto::keypair::PrivateKey> ec_key =
      crypto::keypair::PrivateKey::FromPrivateKeyInfo(
          base::as_byte_span(secrets.private_key()));
  ASSERT_TRUE(ec_key.has_value());
  EXPECT_TRUE(ec_key->IsEcP384());

  // Assert the created P-384 passkey.
  IOSPasskeyClient::RequestInfo assert_request_info(
      web::kMainFakeFrameId, "assert_request_id",
      autofill::RemoteFrameToken(
          *autofill::DeserializeJavaScriptFrameId(kMainRemoteFrameId)));
  PasskeyRequestParams assert_base_params(
      std::move(assert_request_info),
      device::PublicKeyCredentialRpEntity(kRpId), /*challenge=*/{5, 6, 7, 8},
      device::UserVerificationRequirement::kPreferred,
      PasskeyRequestParams::RequestType::kModal, PasskeyExtensionData());
  AssertionRequestParams assert_params(std::move(assert_base_params),
                                       /*allow_credentials=*/{});
  passkey_tab_helper()->HandleGetRequestedEvent(std::move(assert_params));
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return client_->DidShowSuggestionBottomSheet(); }));

  passkey_tab_helper()->StartPasskeyAssertion("assert_request_id",
                                              passkeys[0].credential_id(),
                                              /*did_complete_uv=*/true);
  EXPECT_NE(GetLastJavaScriptCall().find(kResolveAssertionRequestJsCall),
            std::u16string::npos);
}

}  // namespace webauthn
