// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/webauthn/gpm/gpm_browser_authenticator_controller.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/trusted_vault/trusted_vault_service_factory.h"
#include "chrome/browser/webauthn/authenticator_request_dialog_model.h"
#include "chrome/browser/webauthn/gpm/gpm_browser_authenticator.h"
#include "chrome/browser/webauthn/gpm/gpm_pin.h"
#include "chrome/browser/webauthn/gpm/local_user_verification.h"
#include "chrome/browser/webauthn/gpm_enclave_controller.h"
#include "chrome/browser/webauthn/gpm_pin_availability.h"
#include "chrome/browser/webauthn/gpm_pin_service.h"
#include "chrome/browser/webauthn/gpm_pin_service_factory.h"
#include "chrome/browser/webauthn/mock_gpm_pin_service.h"
#include "chrome/browser/webauthn/passkey_model_factory.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/sync/protocol/webauthn_credential_specifics.pb.h"
#include "components/trusted_vault/features.h"
#include "components/trusted_vault/test/fake_trusted_vault_client.h"
#include "components/trusted_vault/test/mock_trusted_vault_throttling_connection.h"
#include "components/trusted_vault/trusted_vault_connection.h"
#include "components/trusted_vault/trusted_vault_key_and_version.h"
#include "components/trusted_vault/trusted_vault_server_constants.h"
#include "components/trusted_vault/trusted_vault_service.h"
#include "components/webauthn/core/browser/passkey_model.h"
#include "components/webauthn/core/browser/passkey_model_utils.h"
#include "components/webauthn/core/browser/test_passkey_model.h"
#include "content/public/browser/browser_context.h"
#include "content/public/test/web_contents_tester.h"
#include "device/fido/mock_fido_discovery_observer.h"
#include "device/fido/public/features.h"
#include "device/fido/public/fido_constants.h"
#include "device/fido/public/fido_types.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace {

using AccountState = GpmBrowserAuthenticatorController::AccountState;
using AuthenticationFactorsResult =
    trusted_vault::DownloadAuthenticationFactorsRegistrationStateResult;
using Step = AuthenticatorRequestDialogModel::Step;

constexpr char kRpId[] = "example.com";
constexpr char kOrigin[] = "https://example.com";
constexpr char kUserEmail[] = "user@example.com";

const trusted_vault::TrustedVaultKeyAndVersion kOlderTrustedVaultKey(
    std::vector<uint8_t>(32, 0x11),
    /*version=*/6);
const trusted_vault::TrustedVaultKeyAndVersion kTrustedVaultKey(
    std::vector<uint8_t>(32, 0x22),
    /*version=*/7);

void PostPinState(webauthn::GpmPinService::PinStateCallback cb,
                  std::optional<webauthn::GpmPinService::PinState> state) {
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(std::move(cb), std::move(state)));
}

void PostVerifyPin(webauthn::GpmPinService::VerifyPinCallback cb,
                   webauthn::GpmPinService::VerifyPinResult result,
                   int remaining_attempts) {
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(std::move(cb), result, remaining_attempts));
}

void PostSetPin(webauthn::GpmPinService::SetPinCallback cb, bool success) {
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(std::move(cb), success));
}

class GpmBrowserAuthenticatorControllerTest
    : public ChromeRenderViewHostTestHarness {
 public:
  GpmBrowserAuthenticatorControllerTest()
      : ChromeRenderViewHostTestHarness(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {
    feature_list_.InitWithFeatures(
        {device::kWebAuthnLocalGpmPasskeys,
         trusted_vault::kTrustedVaultSharedRecoveryFactorsAndEncryption},
        {});
  }

  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    content::WebContentsTester::For(web_contents())
        ->NavigateAndCommit(GURL(kOrigin));

    PasskeyModelFactory::GetInstance()->SetTestingFactoryAndUse(
        profile(),
        base::BindRepeating(
            [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
              return std::make_unique<webauthn::TestPasskeyModel>();
            }));

    TrustedVaultServiceFactory::GetInstance()->SetTestingFactoryAndUse(
        profile(),
        base::BindRepeating(
            &GpmBrowserAuthenticatorControllerTest::BuildTrustedVaultService,
            base::Unretained(this)));

    webauthn::GpmPinServiceFactory::GetInstance()->SetTestingFactoryAndUse(
        profile(),
        base::BindRepeating(
            &GpmBrowserAuthenticatorControllerTest::BuildMockGpmPinService,
            base::Unretained(this)));

    signin::IdentityManager* identity_manager =
        IdentityManagerFactory::GetForProfile(profile());
    signin::MakePrimaryAccountAvailable(identity_manager, kUserEmail,
                                        signin::ConsentLevel::kSignin);
    account_info_ =
        identity_manager->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin);
  }

  void TearDown() override {
    gpm_pin_service_ = nullptr;
    passkeys_vault_client_ = nullptr;
    ChromeRenderViewHostTestHarness::TearDown();
  }

  std::unique_ptr<KeyedService> BuildMockGpmPinService(
      content::BrowserContext* context) {
    auto service =
        std::make_unique<testing::NiceMock<webauthn::MockGpmPinService>>();
    gpm_pin_service_ = service.get();
    return service;
  }

  std::unique_ptr<KeyedService> BuildTrustedVaultService(
      content::BrowserContext* context) {
    auto chrome_sync_client =
        std::make_unique<trusted_vault::FakeTrustedVaultClient>(
            /*auto_complete_requests=*/true);
    auto passkeys_client =
        std::make_unique<trusted_vault::FakeTrustedVaultClient>(
            /*auto_complete_requests=*/true);
    passkeys_vault_client_ = passkeys_client.get();
    return std::make_unique<trusted_vault::TrustedVaultService>(
        std::move(chrome_sync_client), std::move(passkeys_client));
  }

  void SetRegistrationStateResult(AuthenticationFactorsResult::State state) {
    AuthenticationFactorsResult result;
    result.state = state;
    auto connection = std::make_unique<testing::NiceMock<
        trusted_vault::MockTrustedVaultThrottlingConnection>>();
    EXPECT_CALL(*connection,
                DownloadAuthenticationFactorsRegistrationState(
                    testing::_, trusted_vault::SecurityDomainId::kPasskeys,
                    testing::_, testing::_))
        .WillOnce([result = std::move(result)](
                      const CoreAccountInfo&, trusted_vault::SecurityDomainId,
                      trusted_vault::TrustedVaultConnection::
                          DownloadAuthenticationFactorsRegistrationStateCallback
                              callback,
                      base::RepeatingClosure) mutable {
          std::move(callback).Run(std::move(result));
          return std::make_unique<
              trusted_vault::TrustedVaultConnection::Request>();
        });
    GpmTrustedVaultConnectionProvider::SetOverrideForFrame(
        main_rfh(), std::move(connection));
  }

  sync_pb::WebauthnCredentialSpecifics AddTestPasskey(
      std::vector<uint8_t> user_id = {1, 2, 3, 4},
      bool hidden = false) {
    auto [passkey, public_key_spki_der] =
        webauthn::passkey_model_utils::GeneratePasskeyAndEncryptSecrets(
            kRpId,
            webauthn::PasskeyModel::UserEntity(std::move(user_id), "user",
                                               "User"),
            kTrustedVaultKey,
            /*device_authorization_key=*/std::nullopt,
            webauthn::passkey_model_utils::ExtensionInputData(),
            /*extension_output_data=*/nullptr,
            device::CoseAlgorithmIdentifier::kEs256);
    passkey.set_hidden(hidden);
    PasskeyModelFactory::GetForProfile(profile())->CreatePasskey(passkey);
    return passkey;
  }

  [[nodiscard]] bool WaitForAccountState(
      const GpmBrowserAuthenticatorController& controller,
      AccountState state) {
    return base::test::RunUntil(
        [&] { return controller.account_state_for_testing() == state; });
  }

  void StoreDefaultKey() {
    passkeys_vault_client_->StoreKeys(account_info_.gaia,
                                      {kTrustedVaultKey.key},
                                      kTrustedVaultKey.version, std::nullopt);
  }

  void ExpectFetchPinState(
      std::optional<webauthn::GpmPinService::PinState> state) {
    EXPECT_CALL(*gpm_pin_service_, FetchPinState(account_info_, testing::_))
        .WillOnce([state](const CoreAccountInfo&,
                          webauthn::GpmPinService::PinStateCallback cb) {
          PostPinState(std::move(cb), state);
        });
  }

  void ExpectVerifyPin(std::string expected_pin,
                       webauthn::GpmPinService::VerifyPinResult result,
                       int remaining_attempts = 5) {
    EXPECT_CALL(*gpm_pin_service_,
                VerifyPin(account_info_, testing::_, testing::_))
        .WillOnce([expected_pin = std::move(expected_pin), result,
                   remaining_attempts](
                      const CoreAccountInfo&, webauthn::GpmPin pin,
                      webauthn::GpmPinService::VerifyPinCallback cb) {
          EXPECT_EQ(pin->value(), expected_pin);
          PostVerifyPin(std::move(cb), result, remaining_attempts);
        });
  }

  void ExpectSetPin(std::string expected_pin, bool success) {
    EXPECT_CALL(*gpm_pin_service_,
                SetPin(account_info_, testing::_, testing::_))
        .WillOnce([expected_pin = std::move(expected_pin), success](
                      const CoreAccountInfo&, webauthn::GpmPin pin,
                      webauthn::GpmPinService::SetPinCallback cb) {
          EXPECT_EQ(pin->value(), expected_pin);
          PostSetPin(std::move(cb), success);
        });
  }

 protected:
  base::test::ScopedFeatureList feature_list_;
  webauthn::ScopedLocalUserVerificationOverride local_uv_override_{
      /*supported=*/true};
  CoreAccountInfo account_info_;
  raw_ptr<trusted_vault::FakeTrustedVaultClient> passkeys_vault_client_;
  raw_ptr<testing::NiceMock<webauthn::MockGpmPinService>> gpm_pin_service_;
};

TEST_F(GpmBrowserAuthenticatorControllerTest, MakeCredentialReady) {
  sync_pb::WebauthnCredentialSpecifics existing = AddTestPasskey();
  auto model = base::MakeRefCounted<AuthenticatorRequestDialogModel>(nullptr);
  passkeys_vault_client_->StoreKeys(
      account_info_.gaia, {kOlderTrustedVaultKey.key, kTrustedVaultKey.key},
      kTrustedVaultKey.version, std::nullopt);
  SetRegistrationStateResult(AuthenticationFactorsResult::State::kRecoverable);

  base::test::TestFuture<GpmBrowserAuthenticatorRequest> request_future;
  GpmBrowserAuthenticatorController controller(
      *main_rfh(), *model, kRpId, device::FidoRequestType::kMakeCredential,
      device::UserVerificationRequirement::kRequired,
      request_future.GetCallback());
  ASSERT_TRUE(WaitForAccountState(controller, AccountState::kReady));
  EXPECT_EQ(controller.GetUserVerificationMethod(),
            EnclaveUserVerificationMethod::kUVKeyWithSystemUI);

  controller.OnGPMCreationSelected();
  EXPECT_EQ(model->step(), Step::kGPMCreatePasskey);

  controller.OnGPMCreationConfirmed();
  EXPECT_EQ(local_uv_override_.verify_call_count(), 1);
  GpmBrowserAuthenticatorRequest request = request_future.Take();
  EXPECT_TRUE(request.user_verified);
  const auto* make_data =
      std::get_if<GpmBrowserAuthenticatorRequest::MakeCredential>(
          &request.data);
  ASSERT_TRUE(make_data);
  EXPECT_EQ(make_data->trusted_vault_key, kTrustedVaultKey);
  EXPECT_THAT(make_data->existing_cred_ids,
              testing::ElementsAre(base::ToVector(
                  base::as_byte_span(existing.credential_id()))));

  auto [new_passkey, public_key_spki_der] =
      webauthn::passkey_model_utils::GeneratePasskeyAndEncryptSecrets(
          kRpId,
          webauthn::PasskeyModel::UserEntity(std::vector<uint8_t>{5, 6, 7, 8},
                                             "user2", "User 2"),
          kTrustedVaultKey,
          /*device_authorization_key=*/std::nullopt,
          webauthn::passkey_model_utils::ExtensionInputData(),
          /*extension_output_data=*/nullptr,
          device::CoseAlgorithmIdentifier::kEs256);
  request.save_passkey_callback.Run(new_passkey);

  std::vector<sync_pb::WebauthnCredentialSpecifics> saved =
      PasskeyModelFactory::GetForProfile(profile())->GetPasskeys(
          kRpId, webauthn::PasskeyModel::ShadowedCredentials::kExclude);
  EXPECT_EQ(saved.size(), 2u);
}

// `kGetAssertion` becomes ready immediately from cached local keys without
// querying `TrustedVaultConnection` for registration state.
TEST_F(GpmBrowserAuthenticatorControllerTest, GetAssertionReady) {
  sync_pb::WebauthnCredentialSpecifics passkey = AddTestPasskey();
  auto model = base::MakeRefCounted<AuthenticatorRequestDialogModel>(nullptr);
  passkeys_vault_client_->StoreKeys(
      account_info_.gaia, {kOlderTrustedVaultKey.key, kTrustedVaultKey.key},
      kTrustedVaultKey.version, std::nullopt);

  base::test::TestFuture<GpmBrowserAuthenticatorRequest> request_future;
  GpmBrowserAuthenticatorController controller(
      *main_rfh(), *model, kRpId, device::FidoRequestType::kGetAssertion,
      device::UserVerificationRequirement::kRequired,
      request_future.GetCallback());
  ASSERT_TRUE(WaitForAccountState(controller, AccountState::kReady));

  controller.OnGPMPasskeySelected(
      base::ToVector(base::as_byte_span(passkey.credential_id())));
  EXPECT_EQ(local_uv_override_.verify_call_count(), 1);
  GpmBrowserAuthenticatorRequest request = request_future.Take();
  EXPECT_TRUE(request.user_verified);
  const auto* get_data =
      std::get_if<GpmBrowserAuthenticatorRequest::GetAssertion>(&request.data);
  ASSERT_TRUE(get_data);
  EXPECT_EQ(get_data->trusted_vault_keys,
            (std::vector<trusted_vault::TrustedVaultKeyAndVersion>{
                kOlderTrustedVaultKey, kTrustedVaultKey}));
  EXPECT_EQ(get_data->entity.credential_id(), passkey.credential_id());
}

TEST_F(GpmBrowserAuthenticatorControllerTest,
       GetAssertionIgnoresHiddenCredentials) {
  AddTestPasskey(/*user_id=*/{1, 2, 3, 4}, /*hidden=*/true);
  auto model = base::MakeRefCounted<AuthenticatorRequestDialogModel>(nullptr);
  GpmBrowserAuthenticatorController controller(
      *main_rfh(), *model, kRpId, device::FidoRequestType::kGetAssertion,
      device::UserVerificationRequirement::kRequired, base::DoNothing());

  EXPECT_TRUE(controller.creds().empty());
  EXPECT_FALSE(controller.is_active());
}

TEST_F(GpmBrowserAuthenticatorControllerTest, RecoveryFlow) {
  sync_pb::WebauthnCredentialSpecifics passkey = AddTestPasskey();
  auto model = base::MakeRefCounted<AuthenticatorRequestDialogModel>(nullptr);
  SetRegistrationStateResult(AuthenticationFactorsResult::State::kRecoverable);

  base::test::TestFuture<GpmBrowserAuthenticatorRequest> request_future;
  GpmBrowserAuthenticatorController controller(
      *main_rfh(), *model, kRpId, device::FidoRequestType::kGetAssertion,
      device::UserVerificationRequirement::kRequired,
      request_future.GetCallback());
  ASSERT_TRUE(WaitForAccountState(controller, AccountState::kRecoverable));

  controller.OnGPMPasskeySelected(
      base::ToVector(base::as_byte_span(passkey.credential_id())));
  EXPECT_EQ(model->step(), Step::kGPMTrustThisComputerAssertion);

  controller.OnGPMTrustThisComputer();
  EXPECT_EQ(model->step(), Step::kGPMRecoverSecurityDomain);

  passkeys_vault_client_->StoreKeys(
      account_info_.gaia, {kOlderTrustedVaultKey.key, kTrustedVaultKey.key},
      kTrustedVaultKey.version, std::nullopt);
  GpmBrowserAuthenticatorRequest request = request_future.Take();
  EXPECT_EQ(controller.account_state_for_testing(), AccountState::kReady);
  EXPECT_EQ(controller.GetUserVerificationMethod(),
            EnclaveUserVerificationMethod::kImplicit);
  EXPECT_EQ(local_uv_override_.verify_call_count(), 0);
  EXPECT_TRUE(request.user_verified);
  const auto* get_data =
      std::get_if<GpmBrowserAuthenticatorRequest::GetAssertion>(&request.data);
  ASSERT_TRUE(get_data);
  EXPECT_EQ(get_data->trusted_vault_keys,
            (std::vector<trusted_vault::TrustedVaultKeyAndVersion>{
                kOlderTrustedVaultKey, kTrustedVaultKey}));
}

TEST_F(GpmBrowserAuthenticatorControllerTest, LoadingTimeout) {
  GpmTickAndTaskRunnerProvider::SetOverrideForFrame(
      main_rfh(), task_environment()->GetMockTickClock(),
      task_environment()->GetMainThreadTaskRunner());
  auto connection = std::make_unique<
      testing::NiceMock<trusted_vault::MockTrustedVaultThrottlingConnection>>();
  trusted_vault::TrustedVaultConnection::
      DownloadAuthenticationFactorsRegistrationStateCallback pending_callback;
  EXPECT_CALL(*connection,
              DownloadAuthenticationFactorsRegistrationState(
                  testing::_, trusted_vault::SecurityDomainId::kPasskeys,
                  testing::_, testing::_))
      .WillOnce([&pending_callback](
                    const CoreAccountInfo&, trusted_vault::SecurityDomainId,
                    trusted_vault::TrustedVaultConnection::
                        DownloadAuthenticationFactorsRegistrationStateCallback
                            callback,
                    base::RepeatingClosure) {
        pending_callback = std::move(callback);
        return std::make_unique<
            trusted_vault::TrustedVaultConnection::Request>();
      });
  GpmTrustedVaultConnectionProvider::SetOverrideForFrame(main_rfh(),
                                                         std::move(connection));

  auto model = base::MakeRefCounted<AuthenticatorRequestDialogModel>(nullptr);
  GpmBrowserAuthenticatorController controller(
      *main_rfh(), *model, kRpId, device::FidoRequestType::kMakeCredential,
      device::UserVerificationRequirement::kRequired, base::DoNothing());

  controller.OnGPMCreationSelected();
  EXPECT_EQ(model->step(), Step::kNotStarted);

  task_environment()->FastForwardBy(base::Milliseconds(500));
  EXPECT_EQ(model->step(), Step::kMechanismSelection);
}

// Destroying the controller during UV failure cancellation should not crash.
TEST_F(GpmBrowserAuthenticatorControllerTest,
       SystemUvFailedDestroyingController) {
  class CancelDestroyingObserver
      : public AuthenticatorRequestDialogModel::Observer {
   public:
    explicit CancelDestroyingObserver(
        std::unique_ptr<GpmBrowserAuthenticatorController>* controller)
        : controller_(controller) {}
    void CancelAuthenticatorRequest() override {
      cancelled_ = true;
      controller_->reset();
    }
    bool cancelled() const { return cancelled_; }

   private:
    raw_ptr<std::unique_ptr<GpmBrowserAuthenticatorController>> controller_;
    bool cancelled_ = false;
  };

  webauthn::ScopedLocalUserVerificationOverride failed_uv(
      /*supported=*/true, /*verify_result=*/false);
  sync_pb::WebauthnCredentialSpecifics passkey = AddTestPasskey();
  auto model = base::MakeRefCounted<AuthenticatorRequestDialogModel>(nullptr);
  passkeys_vault_client_->StoreKeys(account_info_.gaia, {kTrustedVaultKey.key},
                                    kTrustedVaultKey.version, std::nullopt);

  std::unique_ptr<GpmBrowserAuthenticatorController> controller;
  CancelDestroyingObserver observer(&controller);
  model->observers.AddObserver(&observer);

  bool request_called = false;
  controller = std::make_unique<GpmBrowserAuthenticatorController>(
      *main_rfh(), *model, kRpId, device::FidoRequestType::kGetAssertion,
      device::UserVerificationRequirement::kRequired,
      base::BindOnce(
          [](bool* called, GpmBrowserAuthenticatorRequest) { *called = true; },
          &request_called));
  ASSERT_TRUE(WaitForAccountState(*controller, AccountState::kReady));

  controller->OnGPMPasskeySelected(
      base::ToVector(base::as_byte_span(passkey.credential_id())));
  EXPECT_EQ(failed_uv.verify_call_count(), 1);
  ASSERT_TRUE(base::test::RunUntil([&] { return observer.cancelled(); }));
  EXPECT_EQ(controller, nullptr);
  EXPECT_FALSE(request_called);
  model->observers.RemoveObserver(&observer);
}

// Destroying the controller mid-UV should cancel the pending verification.
TEST_F(GpmBrowserAuthenticatorControllerTest,
       DestroyingControllerMidSystemUvCancelsRequest) {
  base::OnceCallback<void(bool)> pending_uv_callback;
  webauthn::ScopedLocalUserVerificationOverride async_uv(
      /*supported=*/true,
      base::BindRepeating(
          [](base::OnceCallback<void(bool)>* out,
             base::OnceCallback<void(bool)> cb) { *out = std::move(cb); },
          &pending_uv_callback));
  sync_pb::WebauthnCredentialSpecifics passkey = AddTestPasskey();
  auto model = base::MakeRefCounted<AuthenticatorRequestDialogModel>(nullptr);
  passkeys_vault_client_->StoreKeys(account_info_.gaia, {kTrustedVaultKey.key},
                                    kTrustedVaultKey.version, std::nullopt);

  bool request_called = false;
  auto controller = std::make_unique<GpmBrowserAuthenticatorController>(
      *main_rfh(), *model, kRpId, device::FidoRequestType::kGetAssertion,
      device::UserVerificationRequirement::kRequired,
      base::BindOnce(
          [](bool* called, GpmBrowserAuthenticatorRequest) { *called = true; },
          &request_called));
  ASSERT_TRUE(WaitForAccountState(*controller, AccountState::kReady));

  controller->OnGPMPasskeySelected(
      base::ToVector(base::as_byte_span(passkey.credential_id())));
  ASSERT_FALSE(pending_uv_callback.is_null());
  EXPECT_FALSE(pending_uv_callback.IsCancelled());

  controller.reset();
  EXPECT_TRUE(pending_uv_callback.IsCancelled());

  std::move(pending_uv_callback).Run(true);
  EXPECT_FALSE(request_called);
}

// Cancelling the dialog model mid-UV should cancel the pending verification.
TEST_F(GpmBrowserAuthenticatorControllerTest,
       CancelingModelMidSystemUvCancelsRequest) {
  base::OnceCallback<void(bool)> pending_uv_callback;
  webauthn::ScopedLocalUserVerificationOverride async_uv(
      /*supported=*/true,
      base::BindRepeating(
          [](base::OnceCallback<void(bool)>* out,
             base::OnceCallback<void(bool)> cb) { *out = std::move(cb); },
          &pending_uv_callback));
  sync_pb::WebauthnCredentialSpecifics passkey = AddTestPasskey();
  auto model = base::MakeRefCounted<AuthenticatorRequestDialogModel>(nullptr);
  passkeys_vault_client_->StoreKeys(account_info_.gaia, {kTrustedVaultKey.key},
                                    kTrustedVaultKey.version, std::nullopt);

  bool request_called = false;
  GpmBrowserAuthenticatorController controller(
      *main_rfh(), *model, kRpId, device::FidoRequestType::kGetAssertion,
      device::UserVerificationRequirement::kRequired,
      base::BindOnce(
          [](bool* called, GpmBrowserAuthenticatorRequest) { *called = true; },
          &request_called));
  ASSERT_TRUE(WaitForAccountState(controller, AccountState::kReady));

  controller.OnGPMPasskeySelected(
      base::ToVector(base::as_byte_span(passkey.credential_id())));
  ASSERT_FALSE(pending_uv_callback.is_null());
  EXPECT_FALSE(pending_uv_callback.IsCancelled());

  model->CancelAuthenticatorRequest();
  EXPECT_TRUE(pending_uv_callback.IsCancelled());

  std::move(pending_uv_callback).Run(true);
  EXPECT_FALSE(request_called);
}

TEST_F(GpmBrowserAuthenticatorControllerTest,
       DuplicateStartTransactionIgnored) {
  auto model = base::MakeRefCounted<AuthenticatorRequestDialogModel>(nullptr);
  passkeys_vault_client_->StoreKeys(account_info_.gaia, {kTrustedVaultKey.key},
                                    kTrustedVaultKey.version, std::nullopt);
  SetRegistrationStateResult(AuthenticationFactorsResult::State::kRecoverable);

  auto discovery = std::make_unique<GpmBrowserAuthenticatorDiscovery>();
  testing::NiceMock<device::MockFidoDiscoveryObserver> observer;
  discovery->set_observer(&observer);
  discovery->Start();

  GpmBrowserAuthenticatorController controller(
      *main_rfh(), *model, kRpId, device::FidoRequestType::kMakeCredential,
      device::UserVerificationRequirement::kRequired,
      discovery->GetAddAuthenticatorCallback());

  ASSERT_TRUE(WaitForAccountState(controller, AccountState::kReady));

  base::RunLoop run_loop;
  EXPECT_CALL(observer, AuthenticatorAdded(discovery.get(), testing::_))
      .WillOnce([&] { run_loop.Quit(); });

  controller.OnGPMCreationSelected();
  EXPECT_EQ(model->step(), Step::kGPMCreatePasskey);

  controller.OnGPMCreationConfirmed();
  controller.OnGPMCreationConfirmed();
  run_loop.Run();
  EXPECT_EQ(local_uv_override_.verify_call_count(), 1);
}

// Asserting a passkey without local OS UV should show the arbitrary PIN sheet
// when the account uses an alphanumeric GPM PIN.
TEST_F(GpmBrowserAuthenticatorControllerTest,
       GetAssertionArbitraryPinVerification) {
  webauthn::ScopedLocalUserVerificationOverride unsupported_uv(
      /*supported=*/false);
  sync_pb::WebauthnCredentialSpecifics passkey = AddTestPasskey();
  auto model = base::MakeRefCounted<AuthenticatorRequestDialogModel>(nullptr);
  StoreDefaultKey();
  ExpectFetchPinState(webauthn::GpmPinService::PinState{
      .availability = webauthn::GpmPinAvailability::kGpmPinSetAndUsable,
      .is_arbitrary = true,
  });

  base::test::TestFuture<GpmBrowserAuthenticatorRequest> request_future;
  GpmBrowserAuthenticatorController controller(
      *main_rfh(), *model, kRpId, device::FidoRequestType::kGetAssertion,
      device::UserVerificationRequirement::kRequired,
      request_future.GetCallback());
  ASSERT_TRUE(WaitForAccountState(controller, AccountState::kReady));

  controller.OnGPMPasskeySelected(
      base::ToVector(base::as_byte_span(passkey.credential_id())));
  EXPECT_EQ(model->step(), Step::kGPMEnterArbitraryPin);
  EXPECT_EQ(model->gpm_pin_remaining_attempts_, std::nullopt);

  ExpectVerifyPin("passphrase",
                  webauthn::GpmPinService::VerifyPinResult::kSuccess);
  controller.OnGPMPinEntered(u"passphrase");
  EXPECT_TRUE(request_future.Take().user_verified);
}

// Entering an incorrect GPM PIN should ignore re-entrant actions while in
// flight, update remaining attempts, and allow retrying to succeed.
TEST_F(GpmBrowserAuthenticatorControllerTest,
       PinVerificationIncorrectThenRetrySucceeds) {
  webauthn::ScopedLocalUserVerificationOverride unsupported_uv(
      /*supported=*/false);
  sync_pb::WebauthnCredentialSpecifics passkey = AddTestPasskey();
  auto model = base::MakeRefCounted<AuthenticatorRequestDialogModel>(nullptr);
  StoreDefaultKey();
  ExpectFetchPinState(webauthn::GpmPinService::PinState{
      .availability = webauthn::GpmPinAvailability::kGpmPinSetAndUsable,
      .is_arbitrary = false,
  });

  base::test::TestFuture<GpmBrowserAuthenticatorRequest> request_future;
  GpmBrowserAuthenticatorController controller(
      *main_rfh(), *model, kRpId, device::FidoRequestType::kGetAssertion,
      device::UserVerificationRequirement::kRequired,
      request_future.GetCallback());
  ASSERT_TRUE(WaitForAccountState(controller, AccountState::kReady));

  const std::vector<uint8_t> cred_id =
      base::ToVector(base::as_byte_span(passkey.credential_id()));
  controller.OnGPMPasskeySelected(cred_id);
  EXPECT_EQ(model->step(), Step::kGPMEnterPin);

  webauthn::GpmPinService::VerifyPinCallback first_cb;
  EXPECT_CALL(*gpm_pin_service_,
              VerifyPin(account_info_, testing::_, testing::_))
      .WillOnce([&first_cb](const CoreAccountInfo&, webauthn::GpmPin pin,
                            webauthn::GpmPinService::VerifyPinCallback cb) {
        EXPECT_EQ(pin->value(), "000000");
        first_cb = std::move(cb);
      })
      .WillOnce([](const CoreAccountInfo&, webauthn::GpmPin pin,
                   webauthn::GpmPinService::VerifyPinCallback cb) {
        EXPECT_EQ(pin->value(), "123456");
        PostVerifyPin(std::move(cb),
                      webauthn::GpmPinService::VerifyPinResult::kSuccess, 5);
      });

  controller.OnGPMPinEntered(u"000000");
  EXPECT_TRUE(model->ui_disabled_);
  // Ignore duplicate submissions and re-entrant actions while verification is
  // in flight.
  controller.OnGPMPinEntered(u"000000");
  controller.OnGPMPasskeySelected(cred_id);
  controller.OnGPMForgotPinPressed();
  EXPECT_EQ(model->step(), Step::kGPMEnterPin);
  EXPECT_TRUE(model->ui_disabled_);
  ASSERT_FALSE(first_cb.is_null());

  std::move(first_cb).Run(
      webauthn::GpmPinService::VerifyPinResult::kIncorrectPin, 4);
  EXPECT_EQ(model->step(), Step::kGPMEnterPin);
  EXPECT_FALSE(model->ui_disabled_);
  EXPECT_EQ(model->gpm_pin_remaining_attempts_, 4);

  controller.OnGPMPinEntered(u"123456");
  EXPECT_TRUE(request_future.Take().user_verified);
  EXPECT_EQ(model->gpm_pin_remaining_attempts_, std::nullopt);
}

// Returning kIncorrectPin with zero remaining attempts should transition to
// kGPMLockedPin.
TEST_F(GpmBrowserAuthenticatorControllerTest,
       PinVerificationZeroRemainingAttemptsShowsLockedSheet) {
  webauthn::ScopedLocalUserVerificationOverride unsupported_uv(
      /*supported=*/false);
  sync_pb::WebauthnCredentialSpecifics passkey = AddTestPasskey();
  auto model = base::MakeRefCounted<AuthenticatorRequestDialogModel>(nullptr);
  StoreDefaultKey();
  ExpectFetchPinState(webauthn::GpmPinService::PinState{
      .availability = webauthn::GpmPinAvailability::kGpmPinSetAndUsable,
      .is_arbitrary = false,
  });

  GpmBrowserAuthenticatorController controller(
      *main_rfh(), *model, kRpId, device::FidoRequestType::kGetAssertion,
      device::UserVerificationRequirement::kRequired, base::DoNothing());
  ASSERT_TRUE(WaitForAccountState(controller, AccountState::kReady));

  controller.OnGPMPasskeySelected(
      base::ToVector(base::as_byte_span(passkey.credential_id())));
  EXPECT_EQ(model->step(), Step::kGPMEnterPin);

  ExpectVerifyPin("000000",
                  webauthn::GpmPinService::VerifyPinResult::kIncorrectPin,
                  /*remaining_attempts=*/0);
  controller.OnGPMPinEntered(u"000000");
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return model->step() == Step::kGPMLockedPin; }));
  EXPECT_FALSE(model->ui_disabled_);
  EXPECT_EQ(model->gpm_pin_remaining_attempts_, std::nullopt);
}

// Failing PIN verification with kError should transition to kGPMError.
TEST_F(GpmBrowserAuthenticatorControllerTest,
       PinVerificationErrorShowsGpmError) {
  webauthn::ScopedLocalUserVerificationOverride unsupported_uv(
      /*supported=*/false);
  sync_pb::WebauthnCredentialSpecifics passkey = AddTestPasskey();
  auto model = base::MakeRefCounted<AuthenticatorRequestDialogModel>(nullptr);
  StoreDefaultKey();
  ExpectFetchPinState(webauthn::GpmPinService::PinState{
      .availability = webauthn::GpmPinAvailability::kGpmPinSetAndUsable,
      .is_arbitrary = false,
  });

  bool request_called = false;
  GpmBrowserAuthenticatorController controller(
      *main_rfh(), *model, kRpId, device::FidoRequestType::kGetAssertion,
      device::UserVerificationRequirement::kRequired,
      base::BindOnce(
          [](bool* called, GpmBrowserAuthenticatorRequest) { *called = true; },
          &request_called));
  ASSERT_TRUE(WaitForAccountState(controller, AccountState::kReady));

  controller.OnGPMPasskeySelected(
      base::ToVector(base::as_byte_span(passkey.credential_id())));
  ExpectVerifyPin("123456", webauthn::GpmPinService::VerifyPinResult::kError,
                  /*remaining_attempts=*/0);
  controller.OnGPMPinEntered(u"123456");
  ASSERT_TRUE(
      base::test::RunUntil([&] { return model->step() == Step::kGPMError; }));
  EXPECT_FALSE(request_called);
}

// Failing SetPin during a Forgot PIN flow should transition to kGPMError.
TEST_F(GpmBrowserAuthenticatorControllerTest,
       ForgotPinSetPinFailureShowsError) {
  webauthn::ScopedLocalUserVerificationOverride unsupported_uv(
      /*supported=*/false);
  sync_pb::WebauthnCredentialSpecifics passkey = AddTestPasskey();
  auto model = base::MakeRefCounted<AuthenticatorRequestDialogModel>(nullptr);
  StoreDefaultKey();
  ExpectFetchPinState(webauthn::GpmPinService::PinState{
      .availability = webauthn::GpmPinAvailability::kGpmPinSetAndUsable,
      .is_arbitrary = false,
  });

  bool request_called = false;
  GpmBrowserAuthenticatorController controller(
      *main_rfh(), *model, kRpId, device::FidoRequestType::kGetAssertion,
      device::UserVerificationRequirement::kRequired,
      base::BindOnce(
          [](bool* called, GpmBrowserAuthenticatorRequest) { *called = true; },
          &request_called));
  ASSERT_TRUE(WaitForAccountState(controller, AccountState::kReady));

  controller.OnGPMPasskeySelected(
      base::ToVector(base::as_byte_span(passkey.credential_id())));
  controller.OnGPMForgotPinPressed();
  EXPECT_EQ(model->step(), Step::kGPMReauthForPinReset);
  controller.OnGPMReauthComplete("rapt-token");
  EXPECT_EQ(model->step(), Step::kGPMChangePin);
  controller.OnGPMPinOptionChanged(/*is_arbitrary=*/true);
  EXPECT_EQ(model->step(), Step::kGPMChangeArbitraryPin);
  controller.OnGPMPinOptionChanged(/*is_arbitrary=*/false);
  EXPECT_EQ(model->step(), Step::kGPMChangePin);

  ExpectSetPin("654321", /*success=*/false);
  controller.OnGPMPinEntered(u"654321");
  ASSERT_TRUE(
      base::test::RunUntil([&] { return model->step() == Step::kGPMError; }));
  EXPECT_FALSE(request_called);
}

// Having no GPM PIN and no local OS UV should prompt to create a new PIN via
// trust-computer and GAIA reauth while guarding SetPin in flight.
TEST_F(GpmBrowserAuthenticatorControllerTest, UnsetPinCreatesNewPinForUv) {
  webauthn::ScopedLocalUserVerificationOverride unsupported_uv(
      /*supported=*/false);
  auto model = base::MakeRefCounted<AuthenticatorRequestDialogModel>(nullptr);
  StoreDefaultKey();
  SetRegistrationStateResult(AuthenticationFactorsResult::State::kRecoverable);
  ExpectFetchPinState(webauthn::GpmPinService::PinState{
      .availability = webauthn::GpmPinAvailability::kGpmPinUnset,
      .is_arbitrary = false,
  });

  base::test::TestFuture<GpmBrowserAuthenticatorRequest> request_future;
  GpmBrowserAuthenticatorController controller(
      *main_rfh(), *model, kRpId, device::FidoRequestType::kMakeCredential,
      device::UserVerificationRequirement::kRequired,
      request_future.GetCallback());
  ASSERT_TRUE(WaitForAccountState(controller, AccountState::kReady));
  EXPECT_EQ(controller.GetUserVerificationMethod(),
            EnclaveUserVerificationMethod::kUnsatisfiable);

  controller.OnGPMCreationSelected();
  EXPECT_EQ(model->step(), Step::kGPMTrustThisComputerCreation);
  controller.OnGPMTrustThisComputer();
  EXPECT_EQ(model->step(), Step::kGPMReauthForPinReset);
  controller.OnGPMReauthComplete("rapt-token");
  EXPECT_EQ(model->step(), Step::kGPMCreatePin);
  controller.OnGPMPinOptionChanged(/*is_arbitrary=*/true);
  EXPECT_EQ(model->step(), Step::kGPMCreateArbitraryPin);

  webauthn::GpmPinService::SetPinCallback set_pin_cb;
  EXPECT_CALL(*gpm_pin_service_, SetPin(account_info_, testing::_, testing::_))
      .WillOnce([&set_pin_cb](const CoreAccountInfo&, webauthn::GpmPin pin,
                              webauthn::GpmPinService::SetPinCallback cb) {
        EXPECT_EQ(pin->value(), "abcd1234");
        set_pin_cb = std::move(cb);
      });

  controller.OnGPMPinEntered(u"abcd1234");
  EXPECT_TRUE(model->ui_disabled_);
  // Ignore duplicate submissions and option switches while SetPin is in flight.
  controller.OnGPMPinEntered(u"abcd1234");
  controller.OnGPMPinOptionChanged(/*is_arbitrary=*/false);
  EXPECT_EQ(model->step(), Step::kGPMCreateArbitraryPin);
  ASSERT_FALSE(set_pin_cb.is_null());

  std::move(set_pin_cb).Run(true);
  EXPECT_TRUE(request_future.Take().user_verified);
}

// Failing FetchPinState when local OS UV is unavailable should mark the account
// state kNone and show kGPMError rather than entering PIN creation.
TEST_F(GpmBrowserAuthenticatorControllerTest,
       FetchPinStateFailureShowsGpmError) {
  webauthn::ScopedLocalUserVerificationOverride unsupported_uv(
      /*supported=*/false);
  sync_pb::WebauthnCredentialSpecifics passkey = AddTestPasskey();
  auto model = base::MakeRefCounted<AuthenticatorRequestDialogModel>(nullptr);
  StoreDefaultKey();
  ExpectFetchPinState(std::nullopt);
  EXPECT_CALL(*gpm_pin_service_, SetPin(testing::_, testing::_, testing::_))
      .Times(0);

  GpmBrowserAuthenticatorController controller(
      *main_rfh(), *model, kRpId, device::FidoRequestType::kGetAssertion,
      device::UserVerificationRequirement::kRequired, base::DoNothing());
  ASSERT_TRUE(WaitForAccountState(controller, AccountState::kNone));
  EXPECT_EQ(controller.GetUserVerificationMethod(), std::nullopt);

  controller.OnGPMPasskeySelected(
      base::ToVector(base::as_byte_span(passkey.credential_id())));
  EXPECT_EQ(model->step(), Step::kGPMError);
}

// Recovering vault keys without local OS UV or a usable GPM PIN should prompt
// to create a PIN before starting the transaction.
TEST_F(GpmBrowserAuthenticatorControllerTest,
       RecoveryWithoutSystemUvPromptsCreatePinWhenUnset) {
  webauthn::ScopedLocalUserVerificationOverride unsupported_uv(
      /*supported=*/false);
  sync_pb::WebauthnCredentialSpecifics passkey = AddTestPasskey();
  auto model = base::MakeRefCounted<AuthenticatorRequestDialogModel>(nullptr);
  SetRegistrationStateResult(AuthenticationFactorsResult::State::kRecoverable);

  base::test::TestFuture<GpmBrowserAuthenticatorRequest> request_future;
  GpmBrowserAuthenticatorController controller(
      *main_rfh(), *model, kRpId, device::FidoRequestType::kGetAssertion,
      device::UserVerificationRequirement::kRequired,
      request_future.GetCallback());
  ASSERT_TRUE(WaitForAccountState(controller, AccountState::kRecoverable));

  controller.OnGPMPasskeySelected(
      base::ToVector(base::as_byte_span(passkey.credential_id())));
  controller.OnGPMTrustThisComputer();
  EXPECT_EQ(model->step(), Step::kGPMRecoverSecurityDomain);

  ExpectFetchPinState(webauthn::GpmPinService::PinState{
      .availability = webauthn::GpmPinAvailability::kGpmPinUnset,
      .is_arbitrary = false,
  });
  StoreDefaultKey();
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return model->step() == Step::kGPMCreatePin; }));

  ExpectSetPin("123456", /*success=*/true);
  controller.OnGPMPinEntered(u"123456");
  EXPECT_TRUE(request_future.Take().user_verified);
  EXPECT_EQ(controller.account_state_for_testing(), AccountState::kReady);
}

// Recovering vault keys without local OS UV when a usable GPM PIN already
// exists should skip PIN creation and proceed with implicit UV.
TEST_F(GpmBrowserAuthenticatorControllerTest,
       RecoveryWithoutSystemUvSkipsCreatePinWhenUsable) {
  webauthn::ScopedLocalUserVerificationOverride unsupported_uv(
      /*supported=*/false);
  sync_pb::WebauthnCredentialSpecifics passkey = AddTestPasskey();
  auto model = base::MakeRefCounted<AuthenticatorRequestDialogModel>(nullptr);
  SetRegistrationStateResult(AuthenticationFactorsResult::State::kRecoverable);

  base::test::TestFuture<GpmBrowserAuthenticatorRequest> request_future;
  GpmBrowserAuthenticatorController controller(
      *main_rfh(), *model, kRpId, device::FidoRequestType::kGetAssertion,
      device::UserVerificationRequirement::kRequired,
      request_future.GetCallback());
  ASSERT_TRUE(WaitForAccountState(controller, AccountState::kRecoverable));

  controller.OnGPMPasskeySelected(
      base::ToVector(base::as_byte_span(passkey.credential_id())));
  controller.OnGPMTrustThisComputer();
  ExpectFetchPinState(webauthn::GpmPinService::PinState{
      .availability = webauthn::GpmPinAvailability::kGpmPinSetAndUsable,
      .is_arbitrary = false,
  });
  EXPECT_CALL(*gpm_pin_service_, SetPin(testing::_, testing::_, testing::_))
      .Times(0);

  StoreDefaultKey();
  EXPECT_TRUE(request_future.Take().user_verified);
  EXPECT_EQ(controller.account_state_for_testing(), AccountState::kReady);
  EXPECT_EQ(controller.GetUserVerificationMethod(),
            EnclaveUserVerificationMethod::kImplicit);
}

// Failing FetchPinState after recovery without local OS UV should show
// kGPMError rather than prompting to create a PIN.
TEST_F(GpmBrowserAuthenticatorControllerTest,
       RecoveryWithoutSystemUvFetchPinStateFailureShowsError) {
  webauthn::ScopedLocalUserVerificationOverride unsupported_uv(
      /*supported=*/false);
  sync_pb::WebauthnCredentialSpecifics passkey = AddTestPasskey();
  auto model = base::MakeRefCounted<AuthenticatorRequestDialogModel>(nullptr);
  SetRegistrationStateResult(AuthenticationFactorsResult::State::kRecoverable);

  GpmBrowserAuthenticatorController controller(
      *main_rfh(), *model, kRpId, device::FidoRequestType::kGetAssertion,
      device::UserVerificationRequirement::kRequired, base::DoNothing());
  ASSERT_TRUE(WaitForAccountState(controller, AccountState::kRecoverable));

  controller.OnGPMPasskeySelected(
      base::ToVector(base::as_byte_span(passkey.credential_id())));
  controller.OnGPMTrustThisComputer();
  ExpectFetchPinState(std::nullopt);
  EXPECT_CALL(*gpm_pin_service_, SetPin(testing::_, testing::_, testing::_))
      .Times(0);

  StoreDefaultKey();
  ASSERT_TRUE(
      base::test::RunUntil([&] { return model->step() == Step::kGPMError; }));
}

// Cancelling the dialog model while VerifyPin is in flight should drop the
// pending verification callback without starting a transaction.
TEST_F(GpmBrowserAuthenticatorControllerTest,
       CancelingModelMidPinVerifyDropsCallback) {
  webauthn::ScopedLocalUserVerificationOverride unsupported_uv(
      /*supported=*/false);
  sync_pb::WebauthnCredentialSpecifics passkey = AddTestPasskey();
  auto model = base::MakeRefCounted<AuthenticatorRequestDialogModel>(nullptr);
  StoreDefaultKey();
  ExpectFetchPinState(webauthn::GpmPinService::PinState{
      .availability = webauthn::GpmPinAvailability::kGpmPinSetAndUsable,
      .is_arbitrary = false,
  });

  bool request_called = false;
  GpmBrowserAuthenticatorController controller(
      *main_rfh(), *model, kRpId, device::FidoRequestType::kGetAssertion,
      device::UserVerificationRequirement::kRequired,
      base::BindOnce(
          [](bool* called, GpmBrowserAuthenticatorRequest) { *called = true; },
          &request_called));
  ASSERT_TRUE(WaitForAccountState(controller, AccountState::kReady));

  controller.OnGPMPasskeySelected(
      base::ToVector(base::as_byte_span(passkey.credential_id())));

  webauthn::GpmPinService::VerifyPinCallback pending_cb;
  EXPECT_CALL(*gpm_pin_service_,
              VerifyPin(account_info_, testing::_, testing::_))
      .WillOnce([&pending_cb](const CoreAccountInfo&, webauthn::GpmPin,
                              webauthn::GpmPinService::VerifyPinCallback cb) {
        pending_cb = std::move(cb);
      });

  controller.OnGPMPinEntered(u"123456");
  ASSERT_FALSE(pending_cb.is_null());

  model->CancelAuthenticatorRequest();
  EXPECT_TRUE(pending_cb.IsCancelled());
  std::move(pending_cb)
      .Run(webauthn::GpmPinService::VerifyPinResult::kSuccess, 5);
  EXPECT_FALSE(request_called);
}

// Transitioning to kTimedOut while loading PIN state should cancel the loading
// timeout and ignore a late FetchPinState result without clobbering UI.
TEST_F(GpmBrowserAuthenticatorControllerTest,
       StepTimedOutCancelsWaitingGpmSelection) {
  GpmTickAndTaskRunnerProvider::SetOverrideForFrame(
      main_rfh(), task_environment()->GetMockTickClock(),
      task_environment()->GetMainThreadTaskRunner());
  webauthn::ScopedLocalUserVerificationOverride unsupported_uv(
      /*supported=*/false);
  sync_pb::WebauthnCredentialSpecifics passkey = AddTestPasskey();
  auto model = base::MakeRefCounted<AuthenticatorRequestDialogModel>(nullptr);
  StoreDefaultKey();

  webauthn::GpmPinService::PinStateCallback pin_state_cb;
  EXPECT_CALL(*gpm_pin_service_, FetchPinState(account_info_, testing::_))
      .WillOnce([&pin_state_cb](const CoreAccountInfo&,
                                webauthn::GpmPinService::PinStateCallback cb) {
        pin_state_cb = std::move(cb);
      });

  bool request_called = false;
  GpmBrowserAuthenticatorController controller(
      *main_rfh(), *model, kRpId, device::FidoRequestType::kGetAssertion,
      device::UserVerificationRequirement::kRequired,
      base::BindOnce(
          [](bool* called, GpmBrowserAuthenticatorRequest) { *called = true; },
          &request_called));
  ASSERT_TRUE(base::test::RunUntil([&] { return !pin_state_cb.is_null(); }));

  controller.OnGPMPasskeySelected(
      base::ToVector(base::as_byte_span(passkey.credential_id())));
  EXPECT_EQ(model->step(), Step::kNotStarted);

  model->SetStep(Step::kTimedOut);
  task_environment()->FastForwardBy(base::Milliseconds(500));
  EXPECT_EQ(model->step(), Step::kTimedOut);

  std::move(pin_state_cb)
      .Run(webauthn::GpmPinService::PinState{
          .availability = webauthn::GpmPinAvailability::kGpmPinSetAndUsable,
          .is_arbitrary = false,
      });
  EXPECT_EQ(model->step(), Step::kTimedOut);
  EXPECT_FALSE(request_called);
}

#if !BUILDFLAG(IS_CHROMEOS)
// Signing out mid-request should fail closed with kGPMError before dispatching
// the authenticator transaction.
TEST_F(GpmBrowserAuthenticatorControllerTest, MidRequestSignOutShowsGpmError) {
  webauthn::ScopedLocalUserVerificationOverride unsupported_uv(
      /*supported=*/false);
  sync_pb::WebauthnCredentialSpecifics passkey = AddTestPasskey();
  auto model = base::MakeRefCounted<AuthenticatorRequestDialogModel>(nullptr);
  StoreDefaultKey();
  ExpectFetchPinState(webauthn::GpmPinService::PinState{
      .availability = webauthn::GpmPinAvailability::kGpmPinSetAndUsable,
      .is_arbitrary = false,
  });

  bool request_called = false;
  GpmBrowserAuthenticatorController controller(
      *main_rfh(), *model, kRpId, device::FidoRequestType::kGetAssertion,
      device::UserVerificationRequirement::kRequired,
      base::BindOnce(
          [](bool* called, GpmBrowserAuthenticatorRequest) { *called = true; },
          &request_called));
  ASSERT_TRUE(WaitForAccountState(controller, AccountState::kReady));

  controller.OnGPMPasskeySelected(
      base::ToVector(base::as_byte_span(passkey.credential_id())));
  EXPECT_EQ(model->step(), Step::kGPMEnterPin);

  signin::ClearPrimaryAccount(IdentityManagerFactory::GetForProfile(profile()));
  ExpectVerifyPin("123456", webauthn::GpmPinService::VerifyPinResult::kSuccess);
  controller.OnGPMPinEntered(u"123456");
  ASSERT_TRUE(
      base::test::RunUntil([&] { return model->step() == Step::kGPMError; }));
  EXPECT_FALSE(request_called);
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

// Requesting uv=discouraged without local OS UV should skip FetchPinState and
// complete with user presence only.
TEST_F(GpmBrowserAuthenticatorControllerTest,
       UvDiscouragedWithoutSystemUvSkipsFetchPinState) {
  webauthn::ScopedLocalUserVerificationOverride unsupported_uv(
      /*supported=*/false);
  sync_pb::WebauthnCredentialSpecifics passkey = AddTestPasskey();
  auto model = base::MakeRefCounted<AuthenticatorRequestDialogModel>(nullptr);
  StoreDefaultKey();
  EXPECT_CALL(*gpm_pin_service_, FetchPinState(testing::_, testing::_))
      .Times(0);

  base::test::TestFuture<GpmBrowserAuthenticatorRequest> request_future;
  GpmBrowserAuthenticatorController controller(
      *main_rfh(), *model, kRpId, device::FidoRequestType::kGetAssertion,
      device::UserVerificationRequirement::kDiscouraged,
      request_future.GetCallback());
  ASSERT_TRUE(WaitForAccountState(controller, AccountState::kReady));
  EXPECT_EQ(controller.GetUserVerificationMethod(),
            EnclaveUserVerificationMethod::kUserPresenceOnly);

  controller.OnGPMPasskeySelected(
      base::ToVector(base::as_byte_span(passkey.credential_id())));
  EXPECT_FALSE(request_future.Take().user_verified);
}

}  // namespace
