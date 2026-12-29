// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/webauthn/chrome_authenticator_request_delegate.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_command_line.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "chrome/browser/password_manager/chrome_password_manager_client.h"
#include "chrome/browser/password_manager/chrome_webauthn_credentials_delegate_factory.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/browser/ui/autofill/chrome_autofill_client.h"
#include "chrome/browser/webauthn/authenticator_request_dialog_model.h"
#include "chrome/browser/webauthn/chrome_web_authentication_delegate.h"
#include "chrome/browser/webauthn/fake_password_credential_fetcher.h"
#include "chrome/browser/webauthn/immediate_request_rate_limiter_factory.h"
#include "chrome/browser/webauthn/passkey_model_factory.h"
#include "chrome/browser/webauthn/password_credential_fetcher.h"
#include "chrome/browser/webauthn/password_credential_ui_controller.h"
#include "chrome/browser/webauthn/webauthn_pref_names.h"
#include "chrome/browser/webauthn/webauthn_scoped_fake_unexportable_key_provider.h"
#include "chrome/browser/webauthn/webauthn_switches.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/testing_profile.h"
#include "components/signin/public/base/signin_buildflags.h"
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
#include "chrome/browser/signin/dice_tab_helper.h"
#include "components/signin/public/base/signin_switches.h"
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)
#include "components/keyed_service/core/keyed_service.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/sync/base/user_selectable_type.h"
#include "components/sync/protocol/webauthn_credential_specifics.pb.h"
#include "components/sync/test/test_sync_service.h"
#include "components/webauthn/content/browser/immediate_request_rate_limiter.h"
#include "components/webauthn/core/browser/passkey_model.h"
#include "components/webauthn/core/browser/test_passkey_model.h"
#include "content/public/browser/authenticator_request_client_delegate.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/test/web_contents_tester.h"
#include "device/bluetooth/bluetooth_adapter_factory.h"
#include "device/fido/cable/v2_constants.h"
#include "device/fido/discoverable_credential_metadata.h"
#include "device/fido/fido_device_authenticator.h"
#include "device/fido/fido_discovery_factory.h"
#include "device/fido/fido_request_handler_base.h"
#include "device/fido/network_context_factory.h"
#include "device/fido/public/features.h"
#include "device/fido/public/fido_constants.h"
#include "device/fido/public/fido_types.h"
#include "device/fido/public/public_key_credential_user_entity.h"
#include "device/fido/virtual_ctap2_device.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/common/permissions/permissions_data.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/credentialmanagement/credential_type_flags.mojom.h"
#include "url/gurl.h"
#include "url/origin.h"

#if BUILDFLAG(IS_MAC)
#include "chrome/browser/webauthn/chrome_authenticator_request_delegate_mac.h"
#include "components/os_crypt/common/os_crypt_switches.h"
#include "device/fido/mac/fake_icloud_keychain.h"
#include "device/fido/mac/icloud_keychain.h"
#endif

namespace {

static constexpr char kRpId[] = "example.com";
static constexpr char kOrigin[] = "https://example.com";

constexpr int kRequestPassword =
    static_cast<int>(blink::mojom::CredentialTypeFlags::kPassword);
constexpr int kRequestPublicKey =
    static_cast<int>(blink::mojom::CredentialTypeFlags::kPublicKey);

using TransportAvailabilityInfo =
    device::FidoRequestHandlerBase::TransportAvailabilityInfo;
using UIPresentation =
    content::AuthenticatorRequestClientDelegate::UIPresentation;

class Observer : public testing::NiceMock<
                     ChromeAuthenticatorRequestDelegate::TestObserver> {
 public:
  MOCK_METHOD(void,
              Created,
              (ChromeAuthenticatorRequestDelegate * delegate),
              (override));
  MOCK_METHOD(void,
              OnTransportAvailabilityEnumerated,
              (ChromeAuthenticatorRequestDelegate * delegate,
               TransportAvailabilityInfo* tai),
              (override));
  MOCK_METHOD(void,
              UIShown,
              (ChromeAuthenticatorRequestDelegate * delegate),
              (override));
};

class MockPasswordCredentialUIController
    : public PasswordCredentialUIController {
 public:
  MockPasswordCredentialUIController(
      content::GlobalRenderFrameHostId render_frame_host_id,
      AuthenticatorRequestDialogModel* model)
      : PasswordCredentialUIController(render_frame_host_id, model) {}

  MOCK_METHOD(
      void,
      SetPasswordSelectedCallback,
      (content::AuthenticatorRequestClientDelegate::PasswordSelectedCallback),
      (override));
};

class MockCableDiscoveryFactory : public device::FidoDiscoveryFactory {
 public:
  void set_cable_data(
      device::FidoRequestType request_type,
      const std::optional<std::array<uint8_t, device::cablev2::kQRKeySize>>&
          qr_generator_key,
      device::NetworkContextFactory network_context_factory) override {
    qr_key = qr_generator_key;
    FidoDiscoveryFactory::set_cable_data(request_type, qr_generator_key,
                                         std::move(network_context_factory));
  }

  std::optional<std::array<uint8_t, device::cablev2::kQRKeySize>> qr_key;
};

class MockPasswordManagerClient : public ChromePasswordManagerClient {
 public:
  static MockPasswordManagerClient* Create(content::WebContents* contents) {
    auto client = std::make_unique<MockPasswordManagerClient>(contents);
    auto* raw = client.get();
    contents->SetUserData(UserDataKey(), std::move(client));
    return raw;
  }

  explicit MockPasswordManagerClient(content::WebContents* web_contents)
      : ChromePasswordManagerClient(web_contents) {}

  MOCK_METHOD(void,
              TriggerPersonalizationAndTrustSurvey,
              (std::string_view),
              (override));
};

class ChromeAuthenticatorRequestDelegateTest
    : public ChromeRenderViewHostTestHarness {
 public:
  ChromeAuthenticatorRequestDelegateTest()
      : ChromeRenderViewHostTestHarness(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    // Keeps `DiceTabHelper` from creating a real Bluetooth adapter on the
    // Chrome sign-in page.
    bluetooth_values_ =
        device::BluetoothAdapterFactory::Get()->InitGlobalOverrideValues();
    bluetooth_values_->SetLESupported(false);
    ChromeAuthenticatorRequestDelegate::SetGlobalObserverForTesting(&observer_);
  }

  void TearDown() override {
    ChromeAuthenticatorRequestDelegate::SetGlobalObserverForTesting(nullptr);
    ChromeRenderViewHostTestHarness::TearDown();
  }

 protected:
  TestingProfile::TestingFactories GetTestingFactories() const override {
    return {
        TestingProfile::TestingFactory{
            PasskeyModelFactory::GetInstance(),
            base::BindRepeating(
                [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
                  return std::make_unique<webauthn::TestPasskeyModel>();
                })},
    };
  }

  Observer observer_;
  std::unique_ptr<device::BluetoothAdapterFactory::GlobalOverrideValues>
      bluetooth_values_;
};

class TestAuthenticatorModelObserver final
    : public AuthenticatorRequestDialogModel::Observer {
 public:
  explicit TestAuthenticatorModelObserver(
      AuthenticatorRequestDialogModel* model)
      : model_(model) {
    last_step_ = model_->step();
  }
  ~TestAuthenticatorModelObserver() override {
    if (model_) {
      model_->observers.RemoveObserver(this);
    }
  }

  AuthenticatorRequestDialogModel::Step last_step() { return last_step_; }

  // AuthenticatorRequestDialogModel::Observer:
  void OnStepTransition() override { last_step_ = model_->step(); }

  void OnModelDestroyed(AuthenticatorRequestDialogModel* model) override {
    model_ = nullptr;
  }

 private:
  raw_ptr<AuthenticatorRequestDialogModel> model_;
  AuthenticatorRequestDialogModel::Step last_step_;
};

TEST_F(ChromeAuthenticatorRequestDelegateTest, CableConfiguration) {
  enum class Result {
    kNone,
    k3rdParty,
  };

  const struct {
    const char* origin;
    device::FidoRequestType request_type;
    std::optional<device::ResidentKeyRequirement> resident_key_requirement;
    Result expected_result;
  } kTests[] = {
      {
          "https://example.com",
          device::FidoRequestType::kGetAssertion,
          std::nullopt,
          Result::k3rdParty,
      },
      {
          // a.g.c should still be able to get 3rd-party caBLE
          // if it doesn't send an extension in an assertion request.
          "https://accounts.google.com",
          device::FidoRequestType::kGetAssertion,
          std::nullopt,
          Result::k3rdParty,
      },
      {
          // ... for non-discoverable registration.
          "https://accounts.google.com",
          device::FidoRequestType::kMakeCredential,
          device::ResidentKeyRequirement::kDiscouraged,
          Result::k3rdParty,
      },
      {
          // ... for rk=preferred
          "https://accounts.google.com",
          device::FidoRequestType::kMakeCredential,
          device::ResidentKeyRequirement::kPreferred,
          Result::k3rdParty,
      },
      {
          // ... or rk=required.
          "https://accounts.google.com",
          device::FidoRequestType::kMakeCredential,
          device::ResidentKeyRequirement::kRequired,
          Result::k3rdParty,
      },
  };

  unsigned test_case = 0;
  for (const auto& test : kTests) {
    SCOPED_TRACE(test_case);
    test_case++;

    MockCableDiscoveryFactory discovery_factory;
    ChromeAuthenticatorRequestDelegate delegate(main_rfh());
    delegate.SetRelyingPartyId(kRpId);
    delegate.ConfigureDiscoveries(
        url::Origin::Create(GURL(test.origin)), test.origin,
        content::AuthenticatorRequestClientDelegate::RequestSource::
            kWebAuthentication,
        test.request_type, test.resident_key_requirement,
        device::UserVerificationRequirement::kRequired,
        /*cmtg_key_requested=*/false,
        /*user_name=*/std::nullopt,
        /*is_enclave_authenticator_available=*/false, &discovery_factory);

    switch (test.expected_result) {
      case Result::kNone:
        EXPECT_FALSE(discovery_factory.qr_key.has_value());
        break;

      case Result::k3rdParty:
        EXPECT_TRUE(discovery_factory.qr_key.has_value());
        EXPECT_TRUE(delegate.dialog_model()->cable_qr_string.has_value());
        break;
    }
  }
}

// caBLE tunnels use the frame's storage partition network context, so they
// follow the profile's network configuration, such as its proxy settings.
TEST_F(ChromeAuthenticatorRequestDelegateTest,
       CableUsesStoragePartitionNetworkContext) {
  MockCableDiscoveryFactory discovery_factory;
  ChromeAuthenticatorRequestDelegate delegate(main_rfh());
  delegate.SetRelyingPartyId(kRpId);
  delegate.ConfigureDiscoveries(url::Origin::Create(GURL(kOrigin)), kOrigin,
                                content::AuthenticatorRequestClientDelegate::
                                    RequestSource::kWebAuthentication,
                                device::FidoRequestType::kGetAssertion,
                                /*resident_key_requirement=*/std::nullopt,
                                device::UserVerificationRequirement::kRequired,
                                /*cmtg_key_requested=*/false,
                                /*user_name=*/std::nullopt,
                                /*is_enclave_authenticator_available=*/false,
                                &discovery_factory);

  ASSERT_TRUE(discovery_factory.network_context_factory_for_testing());
  EXPECT_EQ(discovery_factory.network_context_factory_for_testing().Run(),
            main_rfh()->GetStoragePartition()->GetNetworkContext());
}

// With kWebAuthnHybridUseFrameNetworkContext disabled, caBLE tunnels don't use
// the frame's network context. The test harness has no system network context,
// so no factory is set.
TEST_F(ChromeAuthenticatorRequestDelegateTest,
       CableNetworkContextWithoutFrameNetworkContextFeature) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      device::kWebAuthnHybridUseFrameNetworkContext);

  MockCableDiscoveryFactory discovery_factory;
  ChromeAuthenticatorRequestDelegate delegate(main_rfh());
  delegate.SetRelyingPartyId(kRpId);
  delegate.ConfigureDiscoveries(url::Origin::Create(GURL(kOrigin)), kOrigin,
                                content::AuthenticatorRequestClientDelegate::
                                    RequestSource::kWebAuthentication,
                                device::FidoRequestType::kGetAssertion,
                                /*resident_key_requirement=*/std::nullopt,
                                device::UserVerificationRequirement::kRequired,
                                /*cmtg_key_requested=*/false,
                                /*user_name=*/std::nullopt,
                                /*is_enclave_authenticator_available=*/false,
                                &discovery_factory);

  EXPECT_FALSE(discovery_factory.network_context_factory_for_testing());
}

TEST_F(ChromeAuthenticatorRequestDelegateTest, NoExtraDiscoveriesWithoutUI) {
  for (const bool disable_ui : {false, true}) {
    SCOPED_TRACE(disable_ui);

    ChromeAuthenticatorRequestDelegate delegate(main_rfh());
    delegate.SetRelyingPartyId(kRpId);
    if (disable_ui) {
      delegate.SetUIPresentation(UIPresentation::kDisabled);
    }
    MockCableDiscoveryFactory discovery_factory;
    delegate.ConfigureDiscoveries(
        url::Origin::Create(GURL(kOrigin)), kOrigin,
        content::AuthenticatorRequestClientDelegate::RequestSource::
            kWebAuthentication,
        device::FidoRequestType::kMakeCredential,
        device::ResidentKeyRequirement::kPreferred,
        device::UserVerificationRequirement::kRequired,
        /*cmtg_key_requested=*/false,
        /*user_name=*/std::nullopt,
        /*is_enclave_authenticator_available=*/false, &discovery_factory);

    EXPECT_EQ(discovery_factory.qr_key.has_value(), !disable_ui);

    // `discovery_factory.nswindow_` won't be set in any case because it depends
    // on the `RenderFrameHost` having a `BrowserWindow`, which it doesn't in
    // this context.
  }
}

TEST_F(ChromeAuthenticatorRequestDelegateTest, ConditionalUI) {
  // The RenderFrame has to be live for the ChromeWebAuthnCredentialsDelegate to
  // be created.
  content::WebContentsTester::For(web_contents())
      ->NavigateAndCommit(GURL("https://example.com"));
  ChromeWebAuthnCredentialsDelegateFactory::CreateForWebContents(
      web_contents());

  // Enabling conditional mode should cause the modal dialog to stay hidden at
  // the beginning of a request. An omnibar icon might be shown instead.
  for (bool conditional_ui : {true, false}) {
    ChromeAuthenticatorRequestDelegate delegate(main_rfh());
    delegate.SetUIPresentation(conditional_ui ? UIPresentation::kAutofill
                                              : UIPresentation::kModal);
    delegate.SetRelyingPartyId(kRpId);
    AuthenticatorRequestDialogModel* model = delegate.dialog_model();
    TestAuthenticatorModelObserver observer(model);
    model->observers.AddObserver(&observer);
    EXPECT_EQ(observer.last_step(),
              AuthenticatorRequestDialogModel::Step::kNotStarted);
    TransportAvailabilityInfo transports_info;
    transports_info.request_type = device::FidoRequestType::kGetAssertion;
    delegate.OnTransportAvailabilityEnumerated(std::move(transports_info));
    EXPECT_EQ(observer.last_step() ==
                  AuthenticatorRequestDialogModel::Step::kPasskeyAutofill,
              conditional_ui);
  }
}

// Conditional and ambient requests must not dispatch to external authenticators
// (e.g. USB security keys) before the user selects an option. Otherwise, an
// authenticator that cannot satisfy the request can end it with a page-modal
// error.
TEST_F(ChromeAuthenticatorRequestDelegateTest,
       PassiveRequestsDeferExternalAuthenticatorDispatch) {
  content::WebContentsTester::For(web_contents())
      ->NavigateAndCommit(GURL("https://example.com"));
  ChromeWebAuthnCredentialsDelegateFactory::CreateForWebContents(
      web_contents());

  device::FidoDeviceAuthenticator usb_authenticator(
      std::make_unique<device::VirtualCtap2Device>());
  ASSERT_EQ(usb_authenticator.AuthenticatorTransport(),
            device::FidoTransportProtocol::kUsbHumanInterfaceDevice);

  const struct {
    UIPresentation ui_presentation;
    bool expect_embedder_controls_dispatch;
  } kTests[] = {
      {UIPresentation::kAutofill, true},
      {UIPresentation::kAmbient, true},
      {UIPresentation::kModal, false},
  };
  for (const auto& test : kTests) {
    SCOPED_TRACE(static_cast<int>(test.ui_presentation));
    ChromeAuthenticatorRequestDelegate delegate(main_rfh());
    delegate.SetUIPresentation(test.ui_presentation);
    delegate.SetRelyingPartyId(kRpId);
    TransportAvailabilityInfo transports_info;
    transports_info.request_type = device::FidoRequestType::kGetAssertion;
    delegate.OnTransportAvailabilityEnumerated(std::move(transports_info));
    EXPECT_EQ(delegate.EmbedderControlsAuthenticatorDispatch(usb_authenticator),
              test.expect_embedder_controls_dispatch);
  }
}

TEST_F(ChromeAuthenticatorRequestDelegateTest, FilterGoogleComPasskeys) {
  auto HasCreds = device::FidoRequestHandlerBase::RecognizedCredential::
      kHasRecognizedCredential;
  auto NoCreds = device::FidoRequestHandlerBase::RecognizedCredential::
      kNoRecognizedCredential;
  auto UnknownCreds =
      device::FidoRequestHandlerBase::RecognizedCredential::kUnknown;
  constexpr char kGoogle[] = "google.com";
  constexpr char kOtherRpId[] = "example.com";
  struct {
    std::string rp_id;
    device::FidoRequestHandlerBase::RecognizedCredential recognized_credential;
    std::vector<std::string> user_ids;

    device::FidoRequestHandlerBase::RecognizedCredential
        expected_recognized_credential;
    std::vector<std::string> expected_user_ids;
  } kTests[] = {
      {kOtherRpId,
       HasCreds,
       {"GOOGLE_ACCOUNT:c1", "c2"},
       HasCreds,
       {"GOOGLE_ACCOUNT:c1", "c2"}},
      {kGoogle,
       HasCreds,
       {"GOOGLE_ACCOUNT:c1", "c2", "AUTOFILL_AUTH:c3"},
       HasCreds,
       {"GOOGLE_ACCOUNT:c1"}},
      {kGoogle, HasCreds, {"c2", "AUTOFILL_AUTH:c3"}, NoCreds, {}},
      {kGoogle, UnknownCreds, {}, UnknownCreds, {}},
      {kGoogle, HasCreds, {}, HasCreds, {}},
  };

  for (const auto& test : kTests) {
    SCOPED_TRACE(::testing::Message() << "rp_id=" << test.rp_id);
    SCOPED_TRACE(::testing::Message()
                 << "creds=" << base::JoinString(test.user_ids, ","));
    TransportAvailabilityInfo data;
    data.has_empty_allow_list = true;
    data.request_type = device::FidoRequestType::kGetAssertion;
    TransportAvailabilityInfo result;
    EXPECT_CALL(observer_, OnTransportAvailabilityEnumerated)
        .WillOnce([&result](const auto* _, const auto* new_tai) {
          result = std::move(*new_tai);
        });

    for (const std::string& user_id : test.user_ids) {
      data.recognized_credentials.emplace_back(
          device::AuthenticatorType::kOther, test.rp_id,
          std::vector<uint8_t>{0},
          device::PublicKeyCredentialUserEntity(
              std::vector<uint8_t>(user_id.begin(), user_id.end())),
          /*provider_name=*/std::nullopt);
    }
    data.has_platform_authenticator_credential = test.recognized_credential;

    // Mix in an icloud keychain credential. These should not be filtered or
    // affect setting the recognized credentials flag.
    data.recognized_credentials.emplace_back(
        device::AuthenticatorType::kICloudKeychain, test.rp_id,
        std::vector<uint8_t>{0}, device::PublicKeyCredentialUserEntity({1}),
        /*provider_name=*/std::nullopt);
    data.has_icloud_keychain_credential = device::FidoRequestHandlerBase::
        RecognizedCredential::kHasRecognizedCredential;

    ChromeAuthenticatorRequestDelegate delegate(main_rfh());
    delegate.SetRelyingPartyId(test.rp_id);
    delegate.RegisterActionCallbacks(
        base::DoNothing(), base::DoNothing(), base::DoNothing(),
        base::DoNothing(), base::DoNothing(), base::DoNothing(),
        base::DoNothing(), base::DoNothing(), base::DoNothing());
    delegate.OnTransportAvailabilityEnumerated(std::move(data));

    EXPECT_EQ(result.has_platform_authenticator_credential,
              test.expected_recognized_credential);
    EXPECT_EQ(result.has_icloud_keychain_credential,
              device::FidoRequestHandlerBase::RecognizedCredential::
                  kHasRecognizedCredential);
    ASSERT_EQ(result.recognized_credentials.size(),
              test.expected_user_ids.size() + 1);
    for (size_t i = 0; i < test.expected_user_ids.size(); ++i) {
      std::string expected_id = test.expected_user_ids[i];
      EXPECT_EQ(result.recognized_credentials[i].user.id,
                std::vector<uint8_t>(expected_id.begin(), expected_id.end()));
    }
    EXPECT_EQ(result.recognized_credentials.back().source,
              device::AuthenticatorType::kICloudKeychain);
    testing::Mock::VerifyAndClearExpectations(&observer_);
  }
}

TEST_F(ChromeAuthenticatorRequestDelegateTest,
       FilterGoogleComPasskeysWithNonEmptyAllowList) {
  // Regression test for crbug.com/40071851, b/366128135.
  constexpr char kGoogleRpId[] = "google.com";
  TransportAvailabilityInfo data;
  data.has_empty_allow_list = false;
  data.request_type = device::FidoRequestType::kGetAssertion;
  TransportAvailabilityInfo result;
  EXPECT_CALL(observer_, OnTransportAvailabilityEnumerated)
      .WillOnce([&result](const auto* _, const auto* new_tai) {
        result = std::move(*new_tai);
      });

  // User ID doesn't start with the `GOOGLE_ACCOUNT:` prefix that distinguishes
  // them as suitable for login auth.
  std::string user_id = "test user id";
  data.recognized_credentials.emplace_back(
      device::AuthenticatorType::kOther, kGoogleRpId, std::vector<uint8_t>{0},
      device::PublicKeyCredentialUserEntity(
          std::vector<uint8_t>(user_id.begin(), user_id.end())),
      /*provider_name=*/std::nullopt);
  data.has_platform_authenticator_credential = device::FidoRequestHandlerBase::
      RecognizedCredential::kHasRecognizedCredential;

  ChromeAuthenticatorRequestDelegate delegate(main_rfh());
  delegate.SetRelyingPartyId(kGoogleRpId);
  delegate.RegisterActionCallbacks(
      base::DoNothing(), base::DoNothing(), base::DoNothing(),
      base::DoNothing(), base::DoNothing(), base::DoNothing(),
      base::DoNothing(), base::DoNothing(), base::DoNothing());
  delegate.OnTransportAvailabilityEnumerated(std::move(data));

  // Despite lacking the user ID prefix, credentials are not filtered from
  // `recognized_credentials` because the request has a non-empty allow list.
  // The RecognizedCredential status isn't adjusted either.
  ASSERT_EQ(result.recognized_credentials.size(), 1u);
  EXPECT_EQ(result.has_platform_authenticator_credential,
            device::FidoRequestHandlerBase::RecognizedCredential::
                kHasRecognizedCredential);
  testing::Mock::VerifyAndClearExpectations(&observer_);
}

class EnclaveAuthenticatorRequestDelegateTest
    : public ChromeAuthenticatorRequestDelegateTest,
      public testing::WithParamInterface<bool> {
 public:
  EnclaveAuthenticatorRequestDelegateTest() {
    scoped_feature_list_.InitWithFeatureState(
        device::kWebAuthnSoftwareKeysWhenTpmAbsent, GetParam());
  }

 protected:
  TestingProfile::TestingFactories GetTestingFactories() const override {
    TestingProfile::TestingFactories factories =
        ChromeAuthenticatorRequestDelegateTest::GetTestingFactories();
    factories.emplace_back(
        SyncServiceFactory::GetInstance(),
        base::BindRepeating(
            [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
              return std::make_unique<syncer::TestSyncService>();
            }));
    return factories;
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         EnclaveAuthenticatorRequestDelegateTest,
                         testing::Bool());

TEST_P(EnclaveAuthenticatorRequestDelegateTest,
       BrowserProvidedPasskeysAvailable) {
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile());
  signin::MakePrimaryAccountAvailable(identity_manager, "hikari@example.com",
                                      signin::ConsentLevel::kSignin);
  struct {
    bool is_syncing_passwords;
    bool has_unexportable_keys;
    bool expected_passkeys_available;
  } kTestCases[] = {
      // sync unexp result
      {true, true, true},
      {false, true, false},
      {true, false, GetParam()},
  };
  for (const auto& test : kTestCases) {
    SCOPED_TRACE(testing::Message()
                 << "is_syncing_passwords=" << test.is_syncing_passwords);
    SCOPED_TRACE(testing::Message()
                 << "has_unexportable_keys=" << test.has_unexportable_keys);
    ChromeWebAuthenticationDelegate delegate;

    auto* test_sync_service = static_cast<syncer::TestSyncService*>(
        SyncServiceFactory::GetInstance()->GetForProfile(profile()));
    test_sync_service->GetUserSettings()->SetSelectedType(
        syncer::UserSelectableType::kPasswords, test.is_syncing_passwords);

    std::variant<WebAuthnScopedNullUnexportableKeyProvider,
                 WebAuthnScopedFakeUnexportableKeyProvider>
        unexportable_key_provider;
    if (test.has_unexportable_keys) {
      unexportable_key_provider
          .emplace<WebAuthnScopedFakeUnexportableKeyProvider>();
    }

    base::test::TestFuture<bool> future;
    delegate.BrowserProvidedPasskeysAvailable(browser_context(),
                                              future.GetCallback());
    EXPECT_TRUE(future.Wait());
    EXPECT_EQ(future.Get(), test.expected_passkeys_available);
  }
}

// This test is separated from BrowserProvidedPasskeysAvailable because ChromeOS
// does not support clearing the primary account once Chrome is running.
TEST_P(EnclaveAuthenticatorRequestDelegateTest,
       BrowserProvidedPasskeysAvailable_NoAccount) {
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile());
  auto* test_sync_service = static_cast<syncer::TestSyncService*>(
      SyncServiceFactory::GetInstance()->GetForProfile(profile()));
  test_sync_service->GetUserSettings()->SetSelectedType(
      syncer::UserSelectableType::kPasswords, true);
  WebAuthnScopedFakeUnexportableKeyProvider unexportable_key_provider;

  {
    base::test::TestFuture<bool> future;
    ChromeWebAuthenticationDelegate delegate;
    delegate.BrowserProvidedPasskeysAvailable(browser_context(),
                                              future.GetCallback());
    ASSERT_TRUE(future.Wait());
    EXPECT_FALSE(future.Get());
  }
  signin::MakePrimaryAccountAvailable(identity_manager, "hikari@example.com",
                                      signin::ConsentLevel::kSignin);
  {
    base::test::TestFuture<bool> future;
    ChromeWebAuthenticationDelegate delegate;
    delegate.BrowserProvidedPasskeysAvailable(browser_context(),
                                              future.GetCallback());
    ASSERT_TRUE(future.Wait());
    EXPECT_TRUE(future.Get());
  }
}

// Regression test for crbug.com/377724726.
// Tests that being signed in is enough to have
// BrowserProvidedPasskeysAvailable() return true. Sync-the-feature should not
// be necessary as long as the user consented to using passwords and passkeys
// from their Google account.
TEST_P(EnclaveAuthenticatorRequestDelegateTest,
       BrowserProvidedPasskeysAvailableForSignedInUsers) {
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile());
  signin::MakePrimaryAccountAvailable(identity_manager, "hikari@example.com",
                                      signin::ConsentLevel::kSignin);
  auto* test_sync_service = static_cast<syncer::TestSyncService*>(
      SyncServiceFactory::GetInstance()->GetForProfile(profile()));

  // ConsentLevel::kSignin + passwords syncing should be enough.
  test_sync_service->SetSignedIn(signin::ConsentLevel::kSignin);
  test_sync_service->GetUserSettings()->SetSelectedType(
      syncer::UserSelectableType::kPasswords, true);
  WebAuthnScopedFakeUnexportableKeyProvider unexportable_key_provider;

  base::test::TestFuture<bool> future;
  ChromeWebAuthenticationDelegate delegate;
  delegate.BrowserProvidedPasskeysAvailable(browser_context(),
                                            future.GetCallback());
  ASSERT_TRUE(future.Wait());
  EXPECT_TRUE(future.Get());
}

#if BUILDFLAG(IS_MAC)
std::string TouchIdMetadataSecret(ChromeWebAuthenticationDelegate& delegate,
                                  content::BrowserContext* browser_context) {
  return delegate.GetTouchIdAuthenticatorConfig(browser_context)
      ->metadata_secret;
}

TEST_F(ChromeAuthenticatorRequestDelegateTest, TouchIdMetadataSecret) {
  ChromeWebAuthenticationDelegate delegate;
  std::string secret = TouchIdMetadataSecret(delegate, GetBrowserContext());
  EXPECT_EQ(secret.size(), 32u);
  // The secret should be stable.
  EXPECT_EQ(secret, TouchIdMetadataSecret(delegate, GetBrowserContext()));
}

TEST_F(ChromeAuthenticatorRequestDelegateTest,
       TouchIdMetadataSecret_EqualForSameProfile) {
  // Different delegates on the same BrowserContext (Profile) should return
  // the same secret.
  ChromeWebAuthenticationDelegate delegate1;
  ChromeWebAuthenticationDelegate delegate2;
  EXPECT_EQ(TouchIdMetadataSecret(delegate1, GetBrowserContext()),
            TouchIdMetadataSecret(delegate2, GetBrowserContext()));
}

TEST_F(ChromeAuthenticatorRequestDelegateTest,
       TouchIdMetadataSecret_NotEqualForDifferentProfiles) {
  // Different profiles have different secrets.
  auto other_browser_context = CreateBrowserContext();
  ChromeWebAuthenticationDelegate delegate;
  EXPECT_NE(TouchIdMetadataSecret(delegate, GetBrowserContext()),
            TouchIdMetadataSecret(delegate, other_browser_context.get()));
  // Ensure this second secret is actually valid.
  EXPECT_EQ(
      32u, TouchIdMetadataSecret(delegate, other_browser_context.get()).size());
}

#endif  // BUILDFLAG(IS_MAC)

class ChromeAuthenticatorRequestDelegateTestWithPassword
    : public ChromeAuthenticatorRequestDelegateTest,
      public testing::WithParamInterface<bool> {};

TEST_P(ChromeAuthenticatorRequestDelegateTestWithPassword, DiscoverPasswords) {
  bool enable_password = GetParam();
  content::WebContentsTester::For(web_contents())
      ->NavigateAndCommit(GURL(kOrigin));
  ChromeAuthenticatorRequestDelegate delegate(main_rfh());
  auto* password_fetcher = new FakePasswordCredentialFetcher(main_rfh());
  PasswordCredentialFetcher::SetInstanceForTesting(password_fetcher);
  auto password_ui_controller =
      std::make_unique<testing::NiceMock<MockPasswordCredentialUIController>>(
          main_rfh()->GetGlobalId(), delegate.dialog_model());
  delegate.SetPasswordUIControllerForTesting(std::move(password_ui_controller));
  delegate.SetUIPresentation(enable_password ? UIPresentation::kModalImmediate
                                             : UIPresentation::kModal);
  delegate.SetCredentialTypes((enable_password
                                   ? (kRequestPassword | kRequestPublicKey)
                                   : (kRequestPublicKey)));
  delegate.SetRelyingPartyId(kRpId);
  MockCableDiscoveryFactory discovery_factory;

  delegate.ConfigureDiscoveries(url::Origin::Create(GURL(kOrigin)), kOrigin,
                                content::AuthenticatorRequestClientDelegate::
                                    RequestSource::kWebAuthentication,
                                device::FidoRequestType::kGetAssertion,
                                device::ResidentKeyRequirement::kPreferred,
                                device::UserVerificationRequirement::kRequired,
                                /*cmtg_key_requested=*/false,
                                /*user_name=*/std::nullopt,
                                /*is_enclave_authenticator_available=*/false,
                                &discovery_factory);
  EXPECT_EQ(password_fetcher->fetch_passwords_called(), enable_password);

  PasswordCredentialFetcher::SetInstanceForTesting(nullptr);
  // when passwords are not requested, the fetcher is not used.
  if (!enable_password) {
    delete password_fetcher;
  }
}

INSTANTIATE_TEST_SUITE_P(All,
                         ChromeAuthenticatorRequestDelegateTestWithPassword,
                         testing::Bool());

TEST_F(ChromeAuthenticatorRequestDelegateTest,
       TryToShowUiNoImmediateCredentials) {
  content::WebContentsTester::For(web_contents())
      ->NavigateAndCommit(GURL(kOrigin));
  ChromeAuthenticatorRequestDelegate delegate(main_rfh());
  auto* password_fetcher = new FakePasswordCredentialFetcher(main_rfh());
  PasswordCredentialFetcher::SetInstanceForTesting(password_fetcher);
  auto password_ui_controller =
      std::make_unique<testing::NiceMock<MockPasswordCredentialUIController>>(
          main_rfh()->GetGlobalId(), delegate.dialog_model());
  delegate.SetPasswordUIControllerForTesting(std::move(password_ui_controller));
  base::MockCallback<base::OnceClosure> mock_closure;
  delegate.RegisterActionCallbacks(
      base::DoNothing(), mock_closure.Get(), base::DoNothing(),
      base::DoNothing(), base::DoNothing(), base::DoNothing(),
      base::DoNothing(), base::DoNothing(), base::DoNothing());
  delegate.SetUIPresentation(UIPresentation::kModalImmediate);
  delegate.SetCredentialTypes(kRequestPassword | kRequestPublicKey);
  delegate.SetRelyingPartyId(kRpId);
  MockCableDiscoveryFactory discovery_factory;
  PasswordCredentialFetcher::PasswordCredentialsReceivedCallback callback;
  delegate.ConfigureDiscoveries(url::Origin::Create(GURL(kOrigin)), kOrigin,
                                content::AuthenticatorRequestClientDelegate::
                                    RequestSource::kWebAuthentication,
                                device::FidoRequestType::kGetAssertion,
                                device::ResidentKeyRequirement::kPreferred,
                                device::UserVerificationRequirement::kRequired,
                                /*cmtg_key_requested=*/false,
                                /*user_name=*/std::nullopt,
                                /*is_enclave_authenticator_available=*/false,
                                &discovery_factory);
  TransportAvailabilityInfo transports_info;
  transports_info.request_type = device::FidoRequestType::kGetAssertion;

  // still waiting for passwords.
  EXPECT_CALL(mock_closure, Run).Times(0);
  delegate.OnTransportAvailabilityEnumerated(std::move(transports_info));

  EXPECT_CALL(mock_closure, Run).Times(1);
  password_fetcher->InvokeCallback();

  PasswordCredentialFetcher::SetInstanceForTesting(nullptr);
}

TEST_F(ChromeAuthenticatorRequestDelegateTest,
       TryToShowUiHasImmediateCredentials) {
  content::WebContentsTester::For(web_contents())
      ->NavigateAndCommit(GURL(kOrigin));
  ChromeAuthenticatorRequestDelegate delegate(main_rfh());
  auto* password_fetcher = new FakePasswordCredentialFetcher(main_rfh());
  PasswordCredentialFetcher::SetInstanceForTesting(password_fetcher);
  auto password_ui_controller =
      std::make_unique<testing::NiceMock<MockPasswordCredentialUIController>>(
          main_rfh()->GetGlobalId(), delegate.dialog_model());
  delegate.SetPasswordUIControllerForTesting(std::move(password_ui_controller));
  base::MockCallback<base::OnceClosure> mock_closure;
  delegate.RegisterActionCallbacks(
      base::DoNothing(), mock_closure.Get(), base::DoNothing(),
      base::DoNothing(), base::DoNothing(), base::DoNothing(),
      base::DoNothing(), base::DoNothing(), base::DoNothing());
  delegate.SetUIPresentation(UIPresentation::kModalImmediate);
  delegate.SetCredentialTypes(kRequestPassword | kRequestPublicKey);
  delegate.SetRelyingPartyId(kRpId);
  MockCableDiscoveryFactory discovery_factory;
  delegate.ConfigureDiscoveries(url::Origin::Create(GURL(kOrigin)), kOrigin,
                                content::AuthenticatorRequestClientDelegate::
                                    RequestSource::kWebAuthentication,
                                device::FidoRequestType::kGetAssertion,
                                device::ResidentKeyRequirement::kPreferred,
                                device::UserVerificationRequirement::kRequired,
                                /*cmtg_key_requested=*/false,
                                /*user_name=*/std::nullopt,
                                /*is_enclave_authenticator_available=*/false,
                                &discovery_factory);
  TransportAvailabilityInfo transports_info;
  transports_info.request_type = device::FidoRequestType::kGetAssertion;
  transports_info.recognized_credentials = {
      device::DiscoverableCredentialMetadata(
          device::AuthenticatorType::kEnclave, kRpId, {},
          device::PublicKeyCredentialUserEntity(),
          /*provider_name=*/std::nullopt)};

  // still waiting for passwords.
  EXPECT_CALL(mock_closure, Run).Times(0);
  EXPECT_CALL(observer_, OnTransportAvailabilityEnumerated).Times(0);
  delegate.OnTransportAvailabilityEnumerated(std::move(transports_info));

  EXPECT_CALL(mock_closure, Run).Times(0);
  EXPECT_CALL(observer_, OnTransportAvailabilityEnumerated).Times(1);
  password_fetcher->InvokeCallback();

  PasswordCredentialFetcher::SetInstanceForTesting(nullptr);
}

TEST_F(ChromeAuthenticatorRequestDelegateTest,
       OnPasswordSelectedUpdatesDateLastUsed) {
  content::WebContentsTester::For(web_contents())
      ->NavigateAndCommit(GURL(kOrigin));
  ChromeAuthenticatorRequestDelegate delegate(main_rfh());
  auto* password_fetcher = new FakePasswordCredentialFetcher(main_rfh());
  PasswordCredentialFetcher::SetInstanceForTesting(password_fetcher);
  bool update_date_last_used_called = false;
  password_fetcher->set_update_date_last_used_called_ptr(
      &update_date_last_used_called);
  auto password_ui_controller =
      std::make_unique<testing::NiceMock<MockPasswordCredentialUIController>>(
          main_rfh()->GetGlobalId(), delegate.dialog_model());

  content::AuthenticatorRequestClientDelegate::PasswordSelectedCallback
      password_selected_and_date_last_used_callback;
  EXPECT_CALL(*password_ui_controller, SetPasswordSelectedCallback)
      .WillOnce(
          testing::SaveArg<0>(&password_selected_and_date_last_used_callback));
  delegate.SetPasswordUIControllerForTesting(std::move(password_ui_controller));
  delegate.SetUIPresentation(UIPresentation::kModalImmediate);
  delegate.SetCredentialTypes(kRequestPassword | kRequestPublicKey);
  delegate.SetRelyingPartyId(kRpId);
  MockCableDiscoveryFactory discovery_factory;

  delegate.RegisterActionCallbacks(
      base::DoNothing(), base::DoNothing(), base::DoNothing(),
      base::DoNothing(), base::DoNothing(), base::DoNothing(),
      base::DoNothing(), base::DoNothing(), base::DoNothing());

  delegate.ConfigureDiscoveries(url::Origin::Create(GURL(kOrigin)), kOrigin,
                                content::AuthenticatorRequestClientDelegate::
                                    RequestSource::kWebAuthentication,
                                device::FidoRequestType::kGetAssertion,
                                device::ResidentKeyRequirement::kPreferred,
                                device::UserVerificationRequirement::kRequired,
                                /*cmtg_key_requested=*/false,
                                /*user_name=*/std::nullopt,
                                /*is_enclave_authenticator_available=*/false,
                                &discovery_factory);

  // Invoke the callback set on the UI controller, which in turn calls
  // ChromeAuthenticatorRequestDelegate::OnPasswordSelected.
  password_manager::CredentialInfo credential_info;
  credential_info.id = u"test_user";
  credential_info.password = u"test_password";
  password_selected_and_date_last_used_callback.Run(credential_info);

  EXPECT_TRUE(update_date_last_used_called);

  PasswordCredentialFetcher::SetInstanceForTesting(nullptr);
}

class ImmediateMediationRateLimitAuthenticatorRequestDelegateTest
    : public ChromeAuthenticatorRequestDelegateTest {
 protected:
  static constexpr base::TimeDelta kWindowSize = base::Minutes(1);
  static constexpr int kMaxRequestsPerWindow = 2;

  TestingProfile::TestingFactories GetTestingFactories() const override {
    TestingProfile::TestingFactories factories =
        ChromeAuthenticatorRequestDelegateTest::GetTestingFactories();
    factories.emplace_back(
        webauthn::ImmediateRequestRateLimiterFactory::GetInstance(),
        base::BindRepeating(
            [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
              webauthn::ImmediateRequestRateLimiter::Limits limits;
              limits.max_requests_long = kMaxRequestsPerWindow;
              limits.window_seconds_long =
                  static_cast<int>(kWindowSize.InSeconds());
              limits.max_requests_short = kMaxRequestsPerWindow;
              limits.window_seconds_short = 5;
              return std::make_unique<webauthn::ImmediateRequestRateLimiter>(
                  limits);
            }));
    return factories;
  }
};

TEST_F(ImmediateMediationRateLimitAuthenticatorRequestDelegateTest,
       ImmediateMediationRateLimit) {
  // Navigate to commit the origin.
  content::WebContentsTester::For(web_contents())
      ->NavigateAndCommit(GURL(kOrigin));
  ChromeAuthenticatorRequestDelegate delegate(main_rfh());
  delegate.SetRelyingPartyId(kRpId);
  delegate.SetUIPresentation(UIPresentation::kModalImmediate);

  // Register a mock callback for the immediate_not_found case.
  // This is called when MaybeHandleImmediateMediation returns true (e.g., rate
  // limited).
  base::MockCallback<base::OnceClosure> mock_immediate_not_found_callback;
  delegate.RegisterActionCallbacks(
      /*cancel_callback=*/base::DoNothing(),
      mock_immediate_not_found_callback.Get(),
      /*start_over_callback=*/base::DoNothing(),
      /*account_preselected_callback=*/base::DoNothing(),
      /*password_selected_callback=*/base::DoNothing(),
      /*request_callback=*/base::DoNothing(),
      /*cancel_ui_timeout_callback=*/base::DoNothing(),
      /*bluetooth_adapter_power_on_callback=*/base::DoNothing(),
      /*bluetooth_query_status_callback=*/base::DoNothing());

  TransportAvailabilityInfo transports_info;
  transports_info.request_type = device::FidoRequestType::kGetAssertion;
  transports_info.recognized_credentials = {
      device::DiscoverableCredentialMetadata(
          device::AuthenticatorType::kEnclave, kRpId, {},
          device::PublicKeyCredentialUserEntity(),
          /*provider_name=*/std::nullopt)};

  for (int i = 0; i < kMaxRequestsPerWindow; ++i) {
    SCOPED_TRACE(testing::Message() << "Request " << i + 1);
    EXPECT_CALL(mock_immediate_not_found_callback, Run).Times(0);
    // Need to pass a copy as OnTransportAvailabilityEnumerated takes by value.
    TransportAvailabilityInfo info_copy = transports_info;
    delegate.OnTransportAvailabilityEnumerated(std::move(info_copy));
    testing::Mock::VerifyAndClearExpectations(
        &mock_immediate_not_found_callback);
  }

  // The next request should be rate-limited (callback is called).
  {
    SCOPED_TRACE(testing::Message() << "Request " << kMaxRequestsPerWindow + 1);
    EXPECT_CALL(mock_immediate_not_found_callback, Run).Times(1);
    TransportAvailabilityInfo info_copy = transports_info;
    delegate.OnTransportAvailabilityEnumerated(std::move(info_copy));
    testing::Mock::VerifyAndClearExpectations(
        &mock_immediate_not_found_callback);
  }

  // Advance time beyond the window.
  task_environment()->FastForwardBy(kWindowSize + base::Seconds(1));

  // The next request should be allowed again (callback not called).
  {
    SCOPED_TRACE(testing::Message() << "Request after time window");
    EXPECT_CALL(mock_immediate_not_found_callback, Run).Times(0);
    TransportAvailabilityInfo info_copy = transports_info;
    delegate.OnTransportAvailabilityEnumerated(std::move(info_copy));
    testing::Mock::VerifyAndClearExpectations(
        &mock_immediate_not_found_callback);
  }
}

#if BUILDFLAG(IS_WIN)
TEST_F(ChromeAuthenticatorRequestDelegateTest, MagiChromeForceHybridDiscovery) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      switches::kMagiChromePasskeySignIn, {{"flow_type", "autofill"}});

  DiceTabHelper::CreateForWebContents(web_contents());
  DiceTabHelper::FromWebContents(web_contents())
      ->InitializeSigninFlow(
          GURL(kOrigin), signin_metrics::AccessPoint::kSettings,
          signin_metrics::Reason::kSigninPrimaryAccount,
          signin_metrics::PromoAction::PROMO_ACTION_NO_SIGNIN_PROMO, GURL(),
          /*record_signin_started_metrics=*/false, base::DoNothing(),
          base::DoNothing(), base::DoNothing());

  MockCableDiscoveryFactory discovery_factory;
  ChromeAuthenticatorRequestDelegate delegate(main_rfh());
  delegate.SetRelyingPartyId(kRpId);

  delegate.ConfigureDiscoveries(url::Origin::Create(GURL(kOrigin)), kOrigin,
                                content::AuthenticatorRequestClientDelegate::
                                    RequestSource::kWebAuthentication,
                                device::FidoRequestType::kGetAssertion,
                                device::ResidentKeyRequirement::kRequired,
                                device::UserVerificationRequirement::kRequired,
                                /*cmtg_key_requested=*/false,
                                /*user_name=*/std::nullopt,
                                /*is_enclave_authenticator_available=*/false,
                                &discovery_factory);

  EXPECT_TRUE(discovery_factory.force_hybrid_discovery());
}
#endif  // BUILDFLAG(IS_WIN)

class ChromeAuthenticatorRequestDelegateHybridPasskeyTestBase
    : public ChromeAuthenticatorRequestDelegateTest {
 protected:
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  void SetUpChromeSigninPage(
      signin_metrics::Reason reason =
          signin_metrics::Reason::kSigninPrimaryAccount) {
    DiceTabHelper::CreateForWebContents(web_contents());
    DiceTabHelper::FromWebContents(web_contents())
        ->InitializeSigninFlow(
            GURL(kOrigin), signin_metrics::AccessPoint::kSettings, reason,
            signin_metrics::PromoAction::PROMO_ACTION_NO_SIGNIN_PROMO, GURL(),
            /*record_signin_started_metrics=*/false, base::DoNothing(),
            base::DoNothing(), base::DoNothing());
  }
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

  std::unique_ptr<ChromeAuthenticatorRequestDelegate> CreateDelegate(
      MockCableDiscoveryFactory* discovery_factory) {
    auto delegate =
        std::make_unique<ChromeAuthenticatorRequestDelegate>(main_rfh());
    delegate->SetRelyingPartyId(kRpId);
    delegate->ConfigureDiscoveries(
        url::Origin::Create(GURL(kOrigin)), kOrigin,
        content::AuthenticatorRequestClientDelegate::RequestSource::
            kWebAuthentication,
        device::FidoRequestType::kGetAssertion,
        device::ResidentKeyRequirement::kRequired,
        device::UserVerificationRequirement::kRequired,
        /*cmtg_key_requested=*/false,
        /*user_name=*/std::nullopt,
        /*is_enclave_authenticator_available=*/false, discovery_factory);
    return delegate;
  }

  base::test::ScopedFeatureList feature_list_;
  base::HistogramTester histogram_tester_;
};

// The context in which a hybrid request is made.
enum class HybridOutcomeContext {
  // A regular website.
  kWebsite,
  // The Chrome sign-in page.
  kChromeSignin,
};

// Tests `WebAuthentication.Hybrid.Outcome`, which is recorded in every context,
// and `Signin.HybridPasskey.Outcome`, which is only recorded for Chrome sign-in
// requests.
class ChromeAuthenticatorRequestDelegateHybridPasskeyOutcomeTest
    : public ChromeAuthenticatorRequestDelegateHybridPasskeyTestBase,
      public testing::WithParamInterface<HybridOutcomeContext> {
 public:
  void SetUp() override {
    ChromeAuthenticatorRequestDelegateHybridPasskeyTestBase::SetUp();
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
    if (GetParam() == HybridOutcomeContext::kChromeSignin) {
      SetUpChromeSigninPage();
    }
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)
  }

 protected:
  static constexpr char kGeneralOutcome[] = "WebAuthentication.Hybrid.Outcome";
  static constexpr char kSigninOutcome[] = "Signin.HybridPasskey.Outcome";

  using Outcome = ChromeAuthenticatorRequestDelegate::HybridPasskeyOutcome;

  bool IsChromeSignin() const {
    return GetParam() == HybridOutcomeContext::kChromeSignin;
  }

  void ExpectUniqueOutcome(Outcome outcome, int count) {
    histogram_tester_.ExpectUniqueSample(kGeneralOutcome, outcome, count);
    if (IsChromeSignin()) {
      histogram_tester_.ExpectUniqueSample(kSigninOutcome, outcome, count);
    } else {
      histogram_tester_.ExpectTotalCount(kSigninOutcome, 0);
    }
  }

  void ExpectOutcomeBucketCount(Outcome outcome, int count) {
    histogram_tester_.ExpectBucketCount(kGeneralOutcome, outcome, count);
    if (IsChromeSignin()) {
      histogram_tester_.ExpectBucketCount(kSigninOutcome, outcome, count);
    } else {
      histogram_tester_.ExpectTotalCount(kSigninOutcome, 0);
    }
  }

  void ExpectTotalOutcomeCount(int count) {
    histogram_tester_.ExpectTotalCount(kGeneralOutcome, count);
    histogram_tester_.ExpectTotalCount(kSigninOutcome,
                                       IsChromeSignin() ? count : 0);
  }
};

INSTANTIATE_TEST_SUITE_P(
    All,
    ChromeAuthenticatorRequestDelegateHybridPasskeyOutcomeTest,
    testing::Values(
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
        HybridOutcomeContext::kChromeSignin,
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)
        HybridOutcomeContext::kWebsite),
    [](const testing::TestParamInfo<HybridOutcomeContext>& info) {
      return info.param == HybridOutcomeContext::kWebsite ? "Website"
                                                          : "ChromeSignin";
    });

TEST_P(ChromeAuthenticatorRequestDelegateHybridPasskeyOutcomeTest, Success) {
  MockCableDiscoveryFactory discovery_factory;
  auto delegate = CreateDelegate(&discovery_factory);

  delegate->OnCableEventForTesting(device::cablev2::Event::kBLEAdvertReceived);
  delegate->OnCableEventForTesting(device::cablev2::Event::kPhoneConnected);
  delegate->OnCableEventForTesting(device::cablev2::Event::kReady);

  delegate->OnTransactionSuccessful(
      content::AuthenticatorRequestClientDelegate::RequestSource::
          kWebAuthentication,
      device::FidoRequestType::kGetAssertion,
      device::AuthenticatorType::kPhone);

  ExpectUniqueOutcome(Outcome::kSuccess, 1);
}

TEST_P(ChromeAuthenticatorRequestDelegateHybridPasskeyOutcomeTest,
       NonHybridSuccessDoesNotRecordOutcome) {
  MockCableDiscoveryFactory discovery_factory;
  auto delegate = CreateDelegate(&discovery_factory);

  // When signing in with a non-hybrid passkey (e.g. Enclave), no hybrid
  // outcome or drop-off should be logged.
  delegate->OnTransactionSuccessful(
      content::AuthenticatorRequestClientDelegate::RequestSource::
          kWebAuthentication,
      device::FidoRequestType::kGetAssertion,
      device::AuthenticatorType::kEnclave);
  delegate.reset();

  ExpectTotalOutcomeCount(0);
}

TEST_P(ChromeAuthenticatorRequestDelegateHybridPasskeyOutcomeTest,
       NonPhoneFailureAfterScanRecordsOtherAuthenticatorUsed) {
  MockCableDiscoveryFactory discovery_factory;
  auto delegate = CreateDelegate(&discovery_factory);

  base::MockCallback<base::OnceClosure> cancel_callback;
  EXPECT_CALL(cancel_callback, Run());
  delegate->RegisterActionCallbacks(
      cancel_callback.Get(),
      /*immediate_not_found_callback=*/base::DoNothing(),
      /*start_over_callback=*/base::DoNothing(),
      /*account_preselected_callback=*/base::DoNothing(),
      /*password_selected_callback=*/base::DoNothing(),
      /*request_callback=*/base::DoNothing(),
      /*cancel_ui_timeout_callback=*/base::DoNothing(),
      /*bluetooth_adapter_power_on_callback=*/base::DoNothing(),
      /*bluetooth_query_status_callback=*/base::DoNothing());

  // The user scans the QR code, then a different authenticator fails. This is
  // recorded as kOtherAuthenticatorUsed, not mapped from the failure reason.
  delegate->OnCableEventForTesting(device::cablev2::Event::kBLEAdvertReceived);
  delegate->OnCableEventForTesting(device::cablev2::Event::kPhoneConnected);
  delegate->OnTransactionFailed(
      device::AuthenticatorType::kOther,
      ChromeAuthenticatorRequestDelegate::InterestingFailureReason::
          kUserConsentDenied);
  ExpectUniqueOutcome(Outcome::kOtherAuthenticatorUsed, 1);

  // Dismissing the resulting error dialog doesn't record another sample.
  delegate->OnCancelRequest();
  ExpectTotalOutcomeCount(1);
}

TEST_P(ChromeAuthenticatorRequestDelegateHybridPasskeyOutcomeTest,
       NoScanOnDestroyDoesNotRecordOutcome) {
  MockCableDiscoveryFactory discovery_factory;
  auto delegate = CreateDelegate(&discovery_factory);

  // Destroying the delegate without scanning (no caBLE events) does not record
  // an outcome.
  delegate.reset();

  ExpectTotalOutcomeCount(0);
}

TEST_P(ChromeAuthenticatorRequestDelegateHybridPasskeyOutcomeTest,
       NoScanOnCancelDoesNotRecordOutcome) {
  MockCableDiscoveryFactory discovery_factory;
  auto delegate = CreateDelegate(&discovery_factory);

  base::MockCallback<base::OnceClosure> cancel_callback;
  EXPECT_CALL(cancel_callback, Run());
  delegate->RegisterActionCallbacks(
      cancel_callback.Get(),
      /*immediate_not_found_callback=*/base::DoNothing(),
      /*start_over_callback=*/base::DoNothing(),
      /*account_preselected_callback=*/base::DoNothing(),
      /*password_selected_callback=*/base::DoNothing(),
      /*request_callback=*/base::DoNothing(),
      /*cancel_ui_timeout_callback=*/base::DoNothing(),
      /*bluetooth_adapter_power_on_callback=*/base::DoNothing(),
      /*bluetooth_query_status_callback=*/base::DoNothing());

  // Cancelling the request without scanning (no caBLE events) does not record
  // an outcome.
  delegate->OnCancelRequest();

  ExpectTotalOutcomeCount(0);
}

TEST_P(ChromeAuthenticatorRequestDelegateHybridPasskeyOutcomeTest,
       CancelledAfterBleAdvertReceived) {
  MockCableDiscoveryFactory discovery_factory;
  auto delegate = CreateDelegate(&discovery_factory);

  base::MockCallback<base::OnceClosure> cancel_callback;
  EXPECT_CALL(cancel_callback, Run());
  delegate->RegisterActionCallbacks(
      cancel_callback.Get(),
      /*immediate_not_found_callback=*/base::DoNothing(),
      /*start_over_callback=*/base::DoNothing(),
      /*account_preselected_callback=*/base::DoNothing(),
      /*password_selected_callback=*/base::DoNothing(),
      /*request_callback=*/base::DoNothing(),
      /*cancel_ui_timeout_callback=*/base::DoNothing(),
      /*bluetooth_adapter_power_on_callback=*/base::DoNothing(),
      /*bluetooth_query_status_callback=*/base::DoNothing());

  delegate->OnCableEventForTesting(device::cablev2::Event::kBLEAdvertReceived);
  delegate->OnCancelRequest();

  ExpectUniqueOutcome(Outcome::kCancelledAfterBleAdvertReceived, 1);
}

TEST_P(ChromeAuthenticatorRequestDelegateHybridPasskeyOutcomeTest,
       CancelledAfterPhoneConnected) {
  MockCableDiscoveryFactory discovery_factory;
  auto delegate = CreateDelegate(&discovery_factory);

  base::MockCallback<base::OnceClosure> cancel_callback;
  EXPECT_CALL(cancel_callback, Run());
  delegate->RegisterActionCallbacks(
      cancel_callback.Get(),
      /*immediate_not_found_callback=*/base::DoNothing(),
      /*start_over_callback=*/base::DoNothing(),
      /*account_preselected_callback=*/base::DoNothing(),
      /*password_selected_callback=*/base::DoNothing(),
      /*request_callback=*/base::DoNothing(),
      /*cancel_ui_timeout_callback=*/base::DoNothing(),
      /*bluetooth_adapter_power_on_callback=*/base::DoNothing(),
      /*bluetooth_query_status_callback=*/base::DoNothing());

  delegate->OnCableEventForTesting(device::cablev2::Event::kBLEAdvertReceived);
  delegate->OnCableEventForTesting(device::cablev2::Event::kPhoneConnected);
  delegate->OnCancelRequest();

  ExpectUniqueOutcome(Outcome::kCancelledAfterPhoneConnected, 1);
}

TEST_P(ChromeAuthenticatorRequestDelegateHybridPasskeyOutcomeTest,
       CancelledWhileWaitingForPhone) {
  MockCableDiscoveryFactory discovery_factory;
  auto delegate = CreateDelegate(&discovery_factory);

  base::MockCallback<base::OnceClosure> cancel_callback;
  EXPECT_CALL(cancel_callback, Run());
  delegate->RegisterActionCallbacks(
      cancel_callback.Get(),
      /*immediate_not_found_callback=*/base::DoNothing(),
      /*start_over_callback=*/base::DoNothing(),
      /*account_preselected_callback=*/base::DoNothing(),
      /*password_selected_callback=*/base::DoNothing(),
      /*request_callback=*/base::DoNothing(),
      /*cancel_ui_timeout_callback=*/base::DoNothing(),
      /*bluetooth_adapter_power_on_callback=*/base::DoNothing(),
      /*bluetooth_query_status_callback=*/base::DoNothing());

  delegate->OnCableEventForTesting(device::cablev2::Event::kBLEAdvertReceived);
  delegate->OnCableEventForTesting(device::cablev2::Event::kPhoneConnected);
  delegate->OnCableEventForTesting(device::cablev2::Event::kReady);
  delegate->OnCancelRequest();

  ExpectUniqueOutcome(Outcome::kCancelledWhileWaitingForPhone, 1);
}

TEST_P(ChromeAuthenticatorRequestDelegateHybridPasskeyOutcomeTest,
       FailedAfterBleAdvertReceived) {
  MockCableDiscoveryFactory discovery_factory;
  auto delegate = CreateDelegate(&discovery_factory);

  delegate->OnCableEventForTesting(device::cablev2::Event::kBLEAdvertReceived);
  delegate.reset();

  ExpectUniqueOutcome(Outcome::kFailedAfterBleAdvertReceived, 1);
}

TEST_P(ChromeAuthenticatorRequestDelegateHybridPasskeyOutcomeTest,
       FailedAfterPhoneConnected) {
  MockCableDiscoveryFactory discovery_factory;
  auto delegate = CreateDelegate(&discovery_factory);

  delegate->OnCableEventForTesting(device::cablev2::Event::kBLEAdvertReceived);
  delegate->OnCableEventForTesting(device::cablev2::Event::kPhoneConnected);
  delegate.reset();

  ExpectUniqueOutcome(Outcome::kFailedAfterPhoneConnected, 1);
}

TEST_P(ChromeAuthenticatorRequestDelegateHybridPasskeyOutcomeTest,
       FailedWhileWaitingForPhone) {
  MockCableDiscoveryFactory discovery_factory;
  auto delegate = CreateDelegate(&discovery_factory);

  delegate->OnCableEventForTesting(device::cablev2::Event::kBLEAdvertReceived);
  delegate->OnCableEventForTesting(device::cablev2::Event::kPhoneConnected);
  delegate->OnCableEventForTesting(device::cablev2::Event::kReady);
  delegate.reset();

  ExpectUniqueOutcome(Outcome::kFailedWhileWaitingForPhone, 1);
}

TEST_P(ChromeAuthenticatorRequestDelegateHybridPasskeyOutcomeTest,
       CancelledOrNoPasskeysOnPhone_UserConsentDenied) {
  MockCableDiscoveryFactory discovery_factory;
  auto delegate = CreateDelegate(&discovery_factory);

  delegate->OnCableEventForTesting(device::cablev2::Event::kReady);
  delegate->OnTransactionFailed(
      device::AuthenticatorType::kPhone,
      ChromeAuthenticatorRequestDelegate::InterestingFailureReason::
          kUserConsentDenied);

  ExpectUniqueOutcome(Outcome::kCancelledOrNoPasskeysOnPhone, 1);
}

TEST_P(ChromeAuthenticatorRequestDelegateHybridPasskeyOutcomeTest,
       CancelledOrNoPasskeysOnPhone_NoPasskeys) {
  MockCableDiscoveryFactory discovery_factory;
  auto delegate = CreateDelegate(&discovery_factory);

  delegate->OnCableEventForTesting(device::cablev2::Event::kReady);
  delegate->OnTransactionFailed(device::AuthenticatorType::kPhone,
                                ChromeAuthenticatorRequestDelegate::
                                    InterestingFailureReason::kNoPasskeys);

  ExpectUniqueOutcome(Outcome::kCancelledOrNoPasskeysOnPhone, 1);
}

TEST_P(ChromeAuthenticatorRequestDelegateHybridPasskeyOutcomeTest,
       CancelledOrNoPasskeysOnPhone_KeyNotRegistered) {
  MockCableDiscoveryFactory discovery_factory;
  auto delegate = CreateDelegate(&discovery_factory);

  delegate->OnCableEventForTesting(device::cablev2::Event::kReady);
  delegate->OnTransactionFailed(
      device::AuthenticatorType::kPhone,
      ChromeAuthenticatorRequestDelegate::InterestingFailureReason::
          kKeyNotRegistered);

  ExpectUniqueOutcome(Outcome::kCancelledOrNoPasskeysOnPhone, 1);
}

TEST_P(ChromeAuthenticatorRequestDelegateHybridPasskeyOutcomeTest,
       PhoneConsentDeniedRecordsCancelledOnPhoneRegardlessOfStage) {
  MockCableDiscoveryFactory discovery_factory;
  auto delegate = CreateDelegate(&discovery_factory);

  // E.g. a second phone's BLE advert moved the stage back after the first
  // phone became ready.
  delegate->OnCableEventForTesting(device::cablev2::Event::kBLEAdvertReceived);
  delegate->OnTransactionFailed(
      device::AuthenticatorType::kPhone,
      ChromeAuthenticatorRequestDelegate::InterestingFailureReason::
          kUserConsentDenied);

  ExpectUniqueOutcome(Outcome::kCancelledOrNoPasskeysOnPhone, 1);
}

TEST_P(ChromeAuthenticatorRequestDelegateHybridPasskeyOutcomeTest,
       HybridTransportError) {
  MockCableDiscoveryFactory discovery_factory;
  auto delegate = CreateDelegate(&discovery_factory);

  delegate->OnCableEventForTesting(device::cablev2::Event::kBLEAdvertReceived);
  delegate->OnTransactionFailed(
      device::AuthenticatorType::kPhone,
      ChromeAuthenticatorRequestDelegate::InterestingFailureReason::
          kHybridTransportError);

  ExpectUniqueOutcome(Outcome::kHybridTransportError, 1);
}

TEST_P(ChromeAuthenticatorRequestDelegateHybridPasskeyOutcomeTest,
       NonPhoneSuccessAfterScanRecordsOtherAuthenticatorUsed) {
  MockCableDiscoveryFactory discovery_factory;
  auto delegate = CreateDelegate(&discovery_factory);

  // The user scans the QR code, then signs in with a different authenticator
  // (e.g. Google Password Manager).
  delegate->OnCableEventForTesting(device::cablev2::Event::kBLEAdvertReceived);
  delegate->OnCableEventForTesting(device::cablev2::Event::kPhoneConnected);
  delegate->OnCableEventForTesting(device::cablev2::Event::kReady);
  delegate->OnTransactionSuccessful(
      content::AuthenticatorRequestClientDelegate::RequestSource::
          kWebAuthentication,
      device::FidoRequestType::kGetAssertion,
      device::AuthenticatorType::kEnclave);

  ExpectUniqueOutcome(Outcome::kOtherAuthenticatorUsed, 1);

  // Teardown doesn't record another sample.
  delegate.reset();
  ExpectTotalOutcomeCount(1);
}

TEST_P(ChromeAuthenticatorRequestDelegateHybridPasskeyOutcomeTest,
       FailedTimeout) {
  MockCableDiscoveryFactory discovery_factory;
  auto delegate = CreateDelegate(&discovery_factory);

  delegate->OnCableEventForTesting(device::cablev2::Event::kBLEAdvertReceived);
  delegate->OnTransactionFailed(
      /*authenticator_type=*/std::nullopt,
      ChromeAuthenticatorRequestDelegate::InterestingFailureReason::kTimeout);

  ExpectUniqueOutcome(Outcome::kFailedTimeout, 1);
}

TEST_P(ChromeAuthenticatorRequestDelegateHybridPasskeyOutcomeTest,
       TimeoutWithoutScanDoesNotRecordOutcome) {
  MockCableDiscoveryFactory discovery_factory;
  auto delegate = CreateDelegate(&discovery_factory);

  delegate->OnTransactionFailed(
      /*authenticator_type=*/std::nullopt,
      ChromeAuthenticatorRequestDelegate::InterestingFailureReason::kTimeout);

  ExpectTotalOutcomeCount(0);
}

TEST_P(ChromeAuthenticatorRequestDelegateHybridPasskeyOutcomeTest,
       RestartRequestRecordsPriorOutcome) {
  MockCableDiscoveryFactory discovery_factory;
  auto delegate = CreateDelegate(&discovery_factory);

  base::MockCallback<base::RepeatingClosure> start_over_callback;
  delegate->RegisterActionCallbacks(
      /*cancel_callback=*/base::DoNothing(),
      /*immediate_not_found_callback=*/base::DoNothing(),
      start_over_callback.Get(),
      /*account_preselected_callback=*/base::DoNothing(),
      /*password_selected_callback=*/base::DoNothing(),
      /*request_callback=*/base::DoNothing(),
      /*cancel_ui_timeout_callback=*/base::DoNothing(),
      /*bluetooth_adapter_power_on_callback=*/base::DoNothing(),
      /*bluetooth_query_status_callback=*/base::DoNothing());

  // First attempt: phone received BLE advert.
  delegate->OnCableEventForTesting(device::cablev2::Event::kBLEAdvertReceived);

  // Request restarts within the same delegate.
  EXPECT_CALL(start_over_callback, Run());
  delegate->OnStartOver();

  // The first attempt should be recorded as cancelled after BLE advert
  // received.
  ExpectOutcomeBucketCount(Outcome::kCancelledAfterBleAdvertReceived, 1);

  // Discoveries are re-configured for the second attempt.
  delegate->ConfigureDiscoveries(url::Origin::Create(GURL(kOrigin)), kOrigin,
                                 content::AuthenticatorRequestClientDelegate::
                                     RequestSource::kWebAuthentication,
                                 device::FidoRequestType::kGetAssertion,
                                 device::ResidentKeyRequirement::kRequired,
                                 device::UserVerificationRequirement::kRequired,
                                 /*cmtg_key_requested=*/false,
                                 /*user_name=*/std::nullopt,
                                 /*is_enclave_authenticator_available=*/false,
                                 &discovery_factory);

  // Second attempt: proceeds to success.
  delegate->OnCableEventForTesting(device::cablev2::Event::kBLEAdvertReceived);
  delegate->OnCableEventForTesting(device::cablev2::Event::kPhoneConnected);
  delegate->OnCableEventForTesting(device::cablev2::Event::kReady);
  delegate->OnTransactionSuccessful(
      content::AuthenticatorRequestClientDelegate::RequestSource::
          kWebAuthentication,
      device::FidoRequestType::kGetAssertion,
      device::AuthenticatorType::kPhone);

  ExpectOutcomeBucketCount(Outcome::kSuccess, 1);
  ExpectTotalOutcomeCount(2);
}

TEST_P(ChromeAuthenticatorRequestDelegateHybridPasskeyOutcomeTest,
       NotChromeSigninRequestRecordsOnlyGeneralOutcome) {
  std::unique_ptr<content::WebContents> non_signin_web_contents =
      CreateTestWebContents();
  MockCableDiscoveryFactory discovery_factory;
  auto delegate = std::make_unique<ChromeAuthenticatorRequestDelegate>(
      non_signin_web_contents->GetPrimaryMainFrame());
  delegate->SetRelyingPartyId("example.com");
  delegate->ConfigureDiscoveries(
      url::Origin::Create(GURL("https://example.com")), "https://example.com",
      content::AuthenticatorRequestClientDelegate::RequestSource::
          kWebAuthentication,
      device::FidoRequestType::kGetAssertion,
      device::ResidentKeyRequirement::kRequired,
      device::UserVerificationRequirement::kRequired,
      /*cmtg_key_requested=*/false,
      /*user_name=*/std::nullopt,
      /*is_enclave_authenticator_available=*/false, &discovery_factory);

  // Requests from a tab that is not the Chrome sign-in page record
  // WebAuthentication.Hybrid.Outcome but not Signin.HybridPasskey.Outcome,
  // regardless of the context the fixture was set up with.
  delegate->OnCableEventForTesting(device::cablev2::Event::kBLEAdvertReceived);
  delegate.reset();

  histogram_tester_.ExpectUniqueSample(
      kGeneralOutcome, Outcome::kFailedAfterBleAdvertReceived, 1);
  histogram_tester_.ExpectTotalCount(kSigninOutcome, 0);
}

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
TEST_F(ChromeAuthenticatorRequestDelegateHybridPasskeyTestBase,
       SigninOutcomeRecordedWhenMagiChromeFeatureDisabled) {
  feature_list_.InitAndDisableFeature(switches::kMagiChromePasskeySignIn);
  SetUpChromeSigninPage();

  MockCableDiscoveryFactory discovery_factory;
  auto delegate = CreateDelegate(&discovery_factory);

  delegate->OnCableEventForTesting(device::cablev2::Event::kBLEAdvertReceived);
  delegate->OnCableEventForTesting(device::cablev2::Event::kPhoneConnected);
  delegate->OnCableEventForTesting(device::cablev2::Event::kReady);
  delegate->OnTransactionSuccessful(
      content::AuthenticatorRequestClientDelegate::RequestSource::
          kWebAuthentication,
      device::FidoRequestType::kGetAssertion,
      device::AuthenticatorType::kPhone);

#if BUILDFLAG(IS_WIN)
  EXPECT_FALSE(discovery_factory.force_hybrid_discovery());
#endif  // BUILDFLAG(IS_WIN)
  using Outcome = ChromeAuthenticatorRequestDelegate::HybridPasskeyOutcome;
  histogram_tester_.ExpectUniqueSample("WebAuthentication.Hybrid.Outcome",
                                       Outcome::kSuccess, 1);
  histogram_tester_.ExpectUniqueSample("Signin.HybridPasskey.Outcome",
                                       Outcome::kSuccess, 1);
}
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

// The surface on which the hybrid QR code is shown.
enum class HybridQrSurface {
  // Inline in the Autofill dropdown on the Chrome sign-in page. Recorded as
  // `Signin.HybridPasskey.InlineQrEngagement`.
  kInlineAutofill,
  // In the WebAuthn modal dialog. Recorded as
  // `WebAuthentication.Hybrid.QrEngagement`.
  kModal,
};

class ChromeAuthenticatorRequestDelegateHybridPasskeyEngagementTest
    : public ChromeAuthenticatorRequestDelegateHybridPasskeyTestBase,
      public testing::WithParamInterface<HybridQrSurface> {
 public:
  void SetUp() override {
    ChromeAuthenticatorRequestDelegateHybridPasskeyTestBase::SetUp();
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
    if (GetParam() == HybridQrSurface::kInlineAutofill) {
      SetUpChromeSigninPage();
    }
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)
  }

 protected:
  using Engagement =
      ChromeAuthenticatorRequestDelegate::HybridPasskeyEngagement;

  // The histogram recorded for the surface under test.
  const char* engagement_histogram() const {
    return GetParam() == HybridQrSurface::kInlineAutofill
               ? "Signin.HybridPasskey.InlineQrEngagement"
               : "WebAuthentication.Hybrid.QrEngagement";
  }

  // The only signal that arms the engagement metric for the surface under
  // test.
  void ShowQrCode(ChromeAuthenticatorRequestDelegate* delegate) {
    switch (GetParam()) {
      case HybridQrSurface::kInlineAutofill:
        delegate->OnHybridPasskeyQrCodeShownInAutofill();
        break;
      case HybridQrSurface::kModal:
        delegate->dialog_model()->SetStep(
            AuthenticatorRequestDialogModel::Step::kCableV2QRCode);
        break;
    }
  }

  void ScanQrCode(ChromeAuthenticatorRequestDelegate* delegate) {
    delegate->OnCableEventForTesting(
        device::cablev2::Event::kBLEAdvertReceived);
  }
};

INSTANTIATE_TEST_SUITE_P(
    All,
    ChromeAuthenticatorRequestDelegateHybridPasskeyEngagementTest,
    testing::Values(
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
        HybridQrSurface::kInlineAutofill,
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)
        HybridQrSurface::kModal),
    [](const testing::TestParamInfo<HybridQrSurface>& info) {
      return info.param == HybridQrSurface::kModal ? "Modal" : "InlineAutofill";
    });

TEST_P(ChromeAuthenticatorRequestDelegateHybridPasskeyEngagementTest,
       ScanWithoutQrEmitsNoSample) {
  MockCableDiscoveryFactory discovery_factory;
  std::unique_ptr<ChromeAuthenticatorRequestDelegate> delegate =
      CreateDelegate(&discovery_factory);

  // A scan can occur in an attempt that never showed the QR code on the
  // surface under test, e.g. one where the QR code was only shown on the
  // other surface.
  ScanQrCode(delegate.get());
  delegate.reset();

  histogram_tester_.ExpectTotalCount(engagement_histogram(), 0);
}

TEST_P(ChromeAuthenticatorRequestDelegateHybridPasskeyEngagementTest,
       RepeatedQrSignalsEmitOneSample) {
  MockCableDiscoveryFactory discovery_factory;
  std::unique_ptr<ChromeAuthenticatorRequestDelegate> delegate =
      CreateDelegate(&discovery_factory);

  // The QR code may be re-shown several times within a single attempt.
  ShowQrCode(delegate.get());
  ShowQrCode(delegate.get());
  ShowQrCode(delegate.get());

  delegate.reset();

  histogram_tester_.ExpectUniqueSample(engagement_histogram(),
                                       Engagement::kNoScanDetected, 1);
}

TEST_P(ChromeAuthenticatorRequestDelegateHybridPasskeyEngagementTest,
       ScanDetectedBucket) {
  MockCableDiscoveryFactory discovery_factory;
  std::unique_ptr<ChromeAuthenticatorRequestDelegate> delegate =
      CreateDelegate(&discovery_factory);

  ShowQrCode(delegate.get());
  ScanQrCode(delegate.get());
  delegate->OnCableEventForTesting(device::cablev2::Event::kPhoneConnected);
  delegate->OnCableEventForTesting(device::cablev2::Event::kReady);
  delegate->OnTransactionSuccessful(
      content::AuthenticatorRequestClientDelegate::RequestSource::
          kWebAuthentication,
      device::FidoRequestType::kGetAssertion,
      device::AuthenticatorType::kPhone);
  delegate.reset();

  histogram_tester_.ExpectUniqueSample(engagement_histogram(),
                                       Engagement::kScanDetected, 1);
}

TEST_P(ChromeAuthenticatorRequestDelegateHybridPasskeyEngagementTest,
       NoScanDetectedBucket) {
  MockCableDiscoveryFactory discovery_factory;
  std::unique_ptr<ChromeAuthenticatorRequestDelegate> delegate =
      CreateDelegate(&discovery_factory);

  // No cable event ever arrives, whether because the user ignored the QR code
  // or because they scanned it and the advert never reached us.
  ShowQrCode(delegate.get());
  delegate.reset();

  histogram_tester_.ExpectUniqueSample(engagement_histogram(),
                                       Engagement::kNoScanDetected, 1);
}

TEST_P(ChromeAuthenticatorRequestDelegateHybridPasskeyEngagementTest,
       StartOverEmitsOneSamplePerAttempt) {
  MockCableDiscoveryFactory discovery_factory;
  std::unique_ptr<ChromeAuthenticatorRequestDelegate> delegate =
      CreateDelegate(&discovery_factory);

  base::MockCallback<base::RepeatingClosure> start_over_callback;
  delegate->RegisterActionCallbacks(
      /*cancel_callback=*/base::DoNothing(),
      /*immediate_not_found_callback=*/base::DoNothing(),
      start_over_callback.Get(),
      /*account_preselected_callback=*/base::DoNothing(),
      /*password_selected_callback=*/base::DoNothing(),
      /*request_callback=*/base::DoNothing(),
      /*cancel_ui_timeout_callback=*/base::DoNothing(),
      /*bluetooth_adapter_power_on_callback=*/base::DoNothing(),
      /*request_ble_permission_callback=*/base::DoNothing());

  // First attempt: the QR code is shown and never scanned.
  ShowQrCode(delegate.get());

  EXPECT_CALL(start_over_callback, Run());
  delegate->OnStartOver();

  histogram_tester_.ExpectUniqueSample(engagement_histogram(),
                                       Engagement::kNoScanDetected, 1);

  // Second attempt: the QR code is shown again and scanned.
  ShowQrCode(delegate.get());
  ScanQrCode(delegate.get());
  delegate.reset();

  histogram_tester_.ExpectBucketCount(engagement_histogram(),
                                      Engagement::kScanDetected, 1);
  histogram_tester_.ExpectTotalCount(engagement_histogram(), 2);
}

TEST_P(ChromeAuthenticatorRequestDelegateHybridPasskeyEngagementTest,
       NotChromeSigninRequestRecordsOnlyModalEngagement) {
  std::unique_ptr<content::WebContents> non_signin_web_contents =
      CreateTestWebContents();
  MockCableDiscoveryFactory discovery_factory;
  auto delegate = std::make_unique<ChromeAuthenticatorRequestDelegate>(
      non_signin_web_contents->GetPrimaryMainFrame());
  delegate->SetRelyingPartyId("example.com");
  delegate->ConfigureDiscoveries(
      url::Origin::Create(GURL("https://example.com")), "https://example.com",
      content::AuthenticatorRequestClientDelegate::RequestSource::
          kWebAuthentication,
      device::FidoRequestType::kGetAssertion,
      device::ResidentKeyRequirement::kRequired,
      device::UserVerificationRequirement::kRequired,
      /*cmtg_key_requested=*/false,
      /*user_name=*/std::nullopt,
      /*is_enclave_authenticator_available=*/false, &discovery_factory);

  ShowQrCode(delegate.get());
  delegate.reset();

  // The inline QR code is only recorded on the Chrome sign-in page, but the
  // modal QR code is recorded for every website.
  if (GetParam() == HybridQrSurface::kModal) {
    histogram_tester_.ExpectUniqueSample(engagement_histogram(),
                                         Engagement::kNoScanDetected, 1);
  } else {
    histogram_tester_.ExpectTotalCount(engagement_histogram(), 0);
  }
}

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
TEST_P(ChromeAuthenticatorRequestDelegateHybridPasskeyEngagementTest,
       NonPrimarySigninRequestRecordsOnlyModalEngagement) {
  SetUpChromeSigninPage(signin_metrics::Reason::kReauthentication);

  MockCableDiscoveryFactory discovery_factory;
  std::unique_ptr<ChromeAuthenticatorRequestDelegate> delegate =
      CreateDelegate(&discovery_factory);

  ShowQrCode(delegate.get());
  delegate.reset();

  if (GetParam() == HybridQrSurface::kModal) {
    histogram_tester_.ExpectUniqueSample(engagement_histogram(),
                                         Engagement::kNoScanDetected, 1);
  } else {
    histogram_tester_.ExpectTotalCount(engagement_histogram(), 0);
  }
}
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

// Tests that a HaT survey is triggered when WebAuthn credentials are used for
// sign-in.
TEST_F(ChromeAuthenticatorRequestDelegateTest,
       TriggerPersonalizationAndTrustSurvey_WebAuthnCredentialUsed) {
  autofill::ChromeAutofillClient::CreateForWebContents(web_contents());
  MockPasswordManagerClient* client =
      MockPasswordManagerClient::Create(web_contents());

  EXPECT_CALL(*client, TriggerPersonalizationAndTrustSurvey(
                           "WebAuthn credential was used"));

  ChromeAuthenticatorRequestDelegate delegate(main_rfh());
  delegate.OnTransactionSuccessful(content::AuthenticatorRequestClientDelegate::
                                       RequestSource::kWebAuthentication,
                                   device::FidoRequestType::kGetAssertion,
                                   device::AuthenticatorType::kEnclave);
}

// Tests that a HaT survey is triggered when WebAuthn credentials are created.
TEST_F(ChromeAuthenticatorRequestDelegateTest,
       TriggerPersonalizationAndTrustSurvey_WebAuthnCredentialCreated) {
  autofill::ChromeAutofillClient::CreateForWebContents(web_contents());
  MockPasswordManagerClient* client =
      MockPasswordManagerClient::Create(web_contents());

  EXPECT_CALL(*client, TriggerPersonalizationAndTrustSurvey(
                           "WebAuthn credential was created"));

  ChromeAuthenticatorRequestDelegate delegate(main_rfh());
  delegate.OnTransactionSuccessful(content::AuthenticatorRequestClientDelegate::
                                       RequestSource::kWebAuthentication,
                                   device::FidoRequestType::kMakeCredential,
                                   device::AuthenticatorType::kOther);
}

// Tests that no HaT survey is triggered when no major Chrome UI interaction is
// required by the user in the WebAuthn flow.
TEST_F(
    ChromeAuthenticatorRequestDelegateTest,
    TriggerPersonalizationAndTrustSurvey_ExcludedWithoutChromeUiInteraction) {
  autofill::ChromeAutofillClient::CreateForWebContents(web_contents());
  MockPasswordManagerClient* client =
      MockPasswordManagerClient::Create(web_contents());

  EXPECT_CALL(*client, TriggerPersonalizationAndTrustSurvey).Times(0);

  ChromeAuthenticatorRequestDelegate delegate(main_rfh());
  delegate.OnTransactionSuccessful(content::AuthenticatorRequestClientDelegate::
                                       RequestSource::kWebAuthentication,
                                   device::FidoRequestType::kGetAssertion,
                                   device::AuthenticatorType::kWinNative);
  delegate.OnTransactionSuccessful(content::AuthenticatorRequestClientDelegate::
                                       RequestSource::kWebAuthentication,
                                   device::FidoRequestType::kGetAssertion,
                                   device::AuthenticatorType::kICloudKeychain);
}

// Tests that a HaT survey is triggered when a WebAuthn sign-in or creation
// offer is dismissed by the user.
TEST_F(ChromeAuthenticatorRequestDelegateTest,
       TriggerPersonalizationAndTrustSurvey_WebAuthnDismissed) {
  autofill::ChromeAutofillClient::CreateForWebContents(web_contents());
  MockPasswordManagerClient* client =
      MockPasswordManagerClient::Create(web_contents());

  EXPECT_CALL(*client, TriggerPersonalizationAndTrustSurvey(
                           "WebAuthn credential sign-in offer dismissed"));
  EXPECT_CALL(*client, TriggerPersonalizationAndTrustSurvey(
                           "WebAuthn credential creation offer dismissed"));

  auto cancel_request_at_step =
      [&](AuthenticatorRequestDialogModel::Step step,
          device::FidoRequestType request_type =
              device::FidoRequestType::kGetAssertion,
          std::vector<device::DiscoverableCredentialMetadata> creds = {}) {
        ChromeAuthenticatorRequestDelegate delegate(main_rfh());
        delegate.RegisterActionCallbacks(
            base::DoNothing(), base::DoNothing(), base::DoNothing(),
            base::DoNothing(), base::DoNothing(), base::DoNothing(),
            base::DoNothing(), base::DoNothing(), base::DoNothing());
        delegate.dialog_model()->request_type = request_type;
        delegate.dialog_model()->SetStep(step);
        delegate.dialog_model()->creds = std::move(creds);
        delegate.OnCancelRequest();
      };

  cancel_request_at_step(AuthenticatorRequestDialogModel::Step::kSelectAccount,
                         device::FidoRequestType::kGetAssertion,
                         {device::DiscoverableCredentialMetadata()});
  cancel_request_at_step(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePasskey,
      device::FidoRequestType::kMakeCredential);
}

}  // namespace

#if BUILDFLAG(IS_MAC)

// These test functions are outside of the anonymous namespace so that
// `FRIEND_TEST_ALL_PREFIXES` works to let them test private functions.

class ChromeAuthenticatorRequestDelegatePrivateTest : public testing::Test {
  // A `BrowserTaskEnvironment` needs to be in-scope in order to create a
  // `TestingProfile`.
  content::BrowserTaskEnvironment task_environment_;
};

TEST_F(ChromeAuthenticatorRequestDelegatePrivateTest, GetICloudKeychainPref) {
  auto override = OverrideICloudKeychainConfiguredForPasskeys(false);
  TestingProfile profile;

  // With `kWebAuthnStaticICloudKeychainPrefDefault` enabled by default, the
  // registered default is static `true` regardless of iCloud Keychain state.
  EXPECT_TRUE(
      profile.GetPrefs()->GetBoolean(prefs::kCreatePasskeysInICloudKeychain));

  // We use a boolean preference as a tristate, so it's worth checking that
  // an unset preference is recognised as such, and that explicitly setting
  // `true` (matching the static default) still produces a set value.
  EXPECT_FALSE(ChromeAuthenticatorRequestDelegate::GetICloudKeychainPref(
                   profile.GetPrefs())
                   .has_value());
  profile.GetPrefs()->SetBoolean(prefs::kCreatePasskeysInICloudKeychain, true);
  EXPECT_EQ(ChromeAuthenticatorRequestDelegate::GetICloudKeychainPref(
                profile.GetPrefs()),
            std::optional<bool>(true));
  profile.GetPrefs()->SetBoolean(prefs::kCreatePasskeysInICloudKeychain, false);
  EXPECT_EQ(ChromeAuthenticatorRequestDelegate::GetICloudKeychainPref(
                profile.GetPrefs()),
            std::optional<bool>(false));
}

TEST_F(ChromeAuthenticatorRequestDelegatePrivateTest,
       GetICloudKeychainPrefHoldback) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      device::kWebAuthnStaticICloudKeychainPrefDefault);

  {
    auto override = OverrideICloudKeychainConfiguredForPasskeys(false);
    TestingProfile profile;
    EXPECT_FALSE(
        profile.GetPrefs()->GetBoolean(prefs::kCreatePasskeysInICloudKeychain));
    EXPECT_FALSE(ChromeAuthenticatorRequestDelegate::GetICloudKeychainPref(
                     profile.GetPrefs())
                     .has_value());
  }

  {
    auto override = OverrideICloudKeychainConfiguredForPasskeys(true);
    TestingProfile profile;
    EXPECT_TRUE(
        profile.GetPrefs()->GetBoolean(prefs::kCreatePasskeysInICloudKeychain));
    EXPECT_FALSE(ChromeAuthenticatorRequestDelegate::GetICloudKeychainPref(
                     profile.GetPrefs())
                     .has_value());
  }
}

TEST_F(ChromeAuthenticatorRequestDelegatePrivateTest,
       ShouldCreateInICloudKeychain) {
  // Safety check that SPC requests never default to iCloud Keychain.
  EXPECT_FALSE(ChromeAuthenticatorRequestDelegate::ShouldCreateInICloudKeychain(
      ChromeAuthenticatorRequestDelegate::RequestSource::
          kSecurePaymentConfirmation,
      /*is_icloud_keychain_configured=*/true,
      /*request_is_for_google_com=*/true,
      /*preference=*/true));

  // For the valid request type, the preference should be controlling if set.
  for (const bool preference : {false, true}) {
    EXPECT_EQ(preference,
              ChromeAuthenticatorRequestDelegate::ShouldCreateInICloudKeychain(
                  ChromeAuthenticatorRequestDelegate::RequestSource::
                      kWebAuthentication,
                  /*is_icloud_keychain_configured=*/true,
                  /*request_is_for_google_com=*/true,
                  /*preference=*/preference));
  }
}

TEST_F(ChromeAuthenticatorRequestDelegatePrivateTest,
       IsICloudKeychainConfiguredForPasskeys) {
  base::test::ScopedFeatureList scoped_feature_list(
      device::kWebAuthnICloudKeychainUseDeviceConfiguredForPasskeys);

  if (__builtin_available(macOS 26.2, *)) {
    // Test binaries lack the passkey entitlement, so `IsSupported()` is false
    // and the system API is not queried.
    ASSERT_FALSE(device::fido::icloud_keychain::IsSupported());
    EXPECT_FALSE(IsICloudKeychainConfiguredForPasskeys());

    {
      auto fake = device::fido::icloud_keychain::NewFake();
      EXPECT_TRUE(IsICloudKeychainConfiguredForPasskeys());

      // `--use-mock-keychain` short-circuits to false even when the fake
      // system interface reports passkeys are configured.
      base::test::ScopedCommandLine command_line;
      command_line.GetProcessCommandLine()->AppendSwitch(
          os_crypt::switches::kUseMockKeychain);
      EXPECT_FALSE(IsICloudKeychainConfiguredForPasskeys());

      // Explicit test override still takes precedence over mock keychain.
      auto override = OverrideICloudKeychainConfiguredForPasskeys(true);
      EXPECT_TRUE(IsICloudKeychainConfiguredForPasskeys());
    }

    {
      auto fake = device::fido::icloud_keychain::
          NewFakeWithDeviceNotConfiguredForPasskeys();
      EXPECT_FALSE(IsICloudKeychainConfiguredForPasskeys());
    }
  } else {
    base::test::ScopedCommandLine command_line;
    command_line.GetProcessCommandLine()->AppendSwitch(
        os_crypt::switches::kUseMockKeychain);
    EXPECT_FALSE(IsICloudKeychainConfiguredForPasskeys());

    auto override = OverrideICloudKeychainConfiguredForPasskeys(true);
    EXPECT_TRUE(IsICloudKeychainConfiguredForPasskeys());
  }
}

#endif
