// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/webauthn/gpm/gpm_browser_authenticator.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "base/base64.h"
#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/strings/string_util.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/trusted_vault/trusted_vault_service_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/webauthn/authenticator_request_dialog_model.h"
#include "chrome/browser/webauthn/chrome_authenticator_request_delegate.h"
#include "chrome/browser/webauthn/enclave_authenticator_browsertest_base.h"
#include "chrome/browser/webauthn/gpm/gpm_browser_authenticator_controller.h"
#include "chrome/browser/webauthn/gpm/gpm_pin.h"
#include "chrome/browser/webauthn/gpm/local_user_verification.h"
#include "chrome/browser/webauthn/gpm_enclave_controller.h"
#include "chrome/browser/webauthn/gpm_pin_availability.h"
#include "chrome/browser/webauthn/gpm_pin_service.h"
#include "chrome/browser/webauthn/gpm_pin_service_factory.h"
#include "chrome/browser/webauthn/mock_gpm_pin_service.h"
#include "chrome/browser/webauthn/test_util.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/sync/protocol/webauthn_credential_specifics.pb.h"
#include "components/trusted_vault/features.h"
#include "components/trusted_vault/trusted_vault_client.h"
#include "components/trusted_vault/trusted_vault_key_and_version.h"
#include "components/trusted_vault/trusted_vault_server_constants.h"
#include "components/trusted_vault/trusted_vault_service.h"
#include "components/webauthn/core/browser/passkey_model.h"
#include "components/webauthn/core/browser/passkey_model_utils.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "crypto/hash.h"
#include "crypto/keypair.h"
#include "crypto/sign.h"
#include "crypto/test_support.h"
#include "device/fido/public/features.h"
#include "device/fido/public/fido_constants.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_MAC)
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "ui/base/base_window.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/gfx/geometry/rect.h"
#endif

#if BUILDFLAG(IS_WIN)
#include "device/fido/win/fake_webauthn_api.h"
#endif

// These tests inherit `EnclaveAuthenticatorTestBase`, which spawns a Rust
// enclave subprocess; Rust/C++ FFI is unsupported under MSan
// (crbug.com/40240570).
#if !defined(MEMORY_SANITIZER)

namespace {

using Step = AuthenticatorRequestDialogModel::Step;

constexpr char kMakeCredentialUvRequired[] = R"((() => {
  return navigator.credentials.create({ publicKey: {
    rp: { name: "www.example.com" },
    user: { id: new Uint8Array([0]), name: "foo", displayName: "Foo Bar" },
    pubKeyCredParams: [{type: "public-key", alg: -7}],
    challenge: new Uint8Array([0]),
    timeout: 10000,
    authenticatorSelection: { userVerification: 'required' },
  }}).then(c => window.domAutomationController.send(
              'webauthn: uv=' +
              ((new Uint8Array(
                c.response.getAuthenticatorData())[32] & 4) != 0)),
           e => window.domAutomationController.send('error ' + e));
})())";

constexpr char kMakeCredentialUvDiscouraged[] = R"((() => {
  return navigator.credentials.create({ publicKey: {
    rp: { name: "www.example.com" },
    user: { id: new Uint8Array([0]), name: "foo", displayName: "" },
    pubKeyCredParams: [{type: "public-key", alg: -7}],
    challenge: new Uint8Array([0]),
    timeout: 10000,
    authenticatorSelection: { userVerification: 'discouraged' },
  }}).then(c => window.domAutomationController.send(
              'webauthn: uv=' +
              ((new Uint8Array(
                c.response.getAuthenticatorData())[32] & 4) != 0)),
           e => window.domAutomationController.send('error ' + e));
})())";

constexpr char kMakeCredentialWithPrf[] = R"((() => {
  return navigator.credentials.create({ publicKey: {
    rp: { name: "www.example.com" },
    user: { id: new Uint8Array([0]), name: "foo", displayName: "Foo Bar" },
    pubKeyCredParams: [{type: "public-key", alg: -7}],
    challenge: new Uint8Array([0]),
    timeout: 10000,
    authenticatorSelection: { userVerification: 'required' },
    extensions: { prf: {} },
  }}).then(c => window.domAutomationController.send(
              'prf enabled=' + c.getClientExtensionResults().prf?.enabled),
           e => window.domAutomationController.send('error ' + e));
})())";

constexpr char kGetAssertionUvRequired[] = R"((() => {
  return navigator.credentials.get({ publicKey: {
    challenge: new Uint8Array([0]),
    timeout: 10000,
    userVerification: 'required',
    allowCredentials: [],
  }}).then(c => window.domAutomationController.send(
              'webauthn: uv=' +
              ((new Uint8Array(c.response.authenticatorData)[32] & 4) != 0)),
           e => window.domAutomationController.send('error ' + e));
})())";

constexpr char kGetAssertionUvPreferred[] = R"((() => {
  return navigator.credentials.get({ publicKey: {
    challenge: new Uint8Array([0]),
    timeout: 10000,
    userVerification: 'preferred',
    allowCredentials: [],
  }}).then(c => window.domAutomationController.send(
              'webauthn: uv=' +
              ((new Uint8Array(c.response.authenticatorData)[32] & 4) != 0)),
           e => window.domAutomationController.send('error ' + e));
})())";

constexpr char kGetAssertionWithPrf[] = R"((() => {
  return navigator.credentials.get({ publicKey: {
    challenge: new Uint8Array([0]),
    timeout: 10000,
    userVerification: 'required',
    allowCredentials: [],
    extensions: {
      prf: { eval: { first: new Uint8Array([1, 2, 3, 4]) } },
    },
  }}).then(c => {
    const first = c.getClientExtensionResults().prf?.results?.first;
    window.domAutomationController.send(
        first && first.byteLength === 32 ? 'prf: OK' : 'prf: missing');
  }, e => window.domAutomationController.send('error ' + e));
})())";

constexpr char kMakeCredentialUnsupportedAlgorithm[] = R"((() => {
  return navigator.credentials.create({ publicKey: {
    rp: { name: "www.example.com" },
    user: { id: new Uint8Array([0]), name: "foo", displayName: "Foo Bar" },
    pubKeyCredParams: [{type: "public-key", alg: -257}],
    challenge: new Uint8Array([0]),
    timeout: 10000,
    authenticatorSelection: {
      userVerification: 'discouraged',
      requireResidentKey: true,
    },
  }}).then(c => window.domAutomationController.send('webauthn: OK'),
           e => window.domAutomationController.send('error ' + e));
})())";

constexpr char kMakeCredentialWithExcludedCredential[] = R"((() => {
  const base64ToArrayBuffer = (base64) => {
    const bytes = window.atob(base64);
    const ret = new Uint8Array(bytes.length);
    for (let i = 0; i < bytes.length; i++) {
      ret[i] = bytes.charCodeAt(i);
    }
    return ret.buffer;
  };
  return navigator.credentials.create({ publicKey: {
    rp: { name: "www.example.com" },
    user: { id: new Uint8Array([0]), name: "foo", displayName: "" },
    pubKeyCredParams: [{type: "public-key", alg: -7}],
    challenge: new Uint8Array([0]),
    timeout: 10000,
    authenticatorSelection: {
      userVerification: 'required',
      requireResidentKey: true,
      authenticatorAttachment: 'platform',
    },
    excludeCredentials: [{
      type: "public-key",
      transports: [],
      id: base64ToArrayBuffer("$1"),
    }],
  }}).then(c => window.domAutomationController.send('webauthn: OK'),
           e => window.domAutomationController.send('error ' + e));
})())";

constexpr char kGetAssertionWithAllowList[] = R"((() => {
  const base64ToArrayBuffer = (base64) => {
    const bytes = window.atob(base64);
    const ret = new Uint8Array(bytes.length);
    for (let i = 0; i < bytes.length; i++) {
      ret[i] = bytes.charCodeAt(i);
    }
    return ret.buffer;
  };
  return navigator.credentials.get({ publicKey: {
    challenge: new Uint8Array([0]),
    timeout: 10000,
    allowCredentials: [{
      type: "public-key",
      id: base64ToArrayBuffer("$1"),
    }],
  }}).then(c => window.domAutomationController.send('webauthn: OK'),
           e => window.domAutomationController.send('error ' + e));
})())";

constexpr char kGetAssertionWithAllowListAndInternalTransport[] = R"((() => {
  const base64ToArrayBuffer = (base64) => {
    const bytes = window.atob(base64);
    const ret = new Uint8Array(bytes.length);
    for (let i = 0; i < bytes.length; i++) {
      ret[i] = bytes.charCodeAt(i);
    }
    return ret.buffer;
  };
  return navigator.credentials.get({ publicKey: {
    challenge: new Uint8Array([0]),
    timeout: 10000,
    userVerification: 'discouraged',
    allowCredentials: [{
      type: "public-key",
      transports: ["internal"],
      id: base64ToArrayBuffer("$1"),
    }],
  }}).then(c => window.domAutomationController.send(
              'webauthn: uv=' +
              ((new Uint8Array(c.response.authenticatorData)[32] & 4) != 0)),
           e => window.domAutomationController.send('error ' + e));
})())";

class GpmBrowserAuthenticatorBrowserTest : public EnclaveAuthenticatorTestBase {
 public:
  class DelegateObserver final
      : public ChromeAuthenticatorRequestDelegate::TestObserver {
   public:
    explicit DelegateObserver(GpmBrowserAuthenticatorBrowserTest* test_instance)
        : test_instance_(test_instance) {}
    ~DelegateObserver() = default;

    void WaitForUI() {
      ui_shown_run_loop_->Run();
      ui_shown_run_loop_ = std::make_unique<base::RunLoop>();
    }

    void WaitForDelegateDestruction() {
      destruction_run_loop_->Run();
      destruction_run_loop_ = std::make_unique<base::RunLoop>();
    }

    void Created(ChromeAuthenticatorRequestDelegate* delegate) override {
      test_instance_->UpdateRequestDelegate(delegate);
      GpmTickAndTaskRunnerProvider::SetOverrideForFrame(
          delegate->GetRenderFrameHost(),
          test_instance_->timer_task_runner_->GetMockTickClock(),
          test_instance_->timer_task_runner_);
    }

    void OnDestroy(ChromeAuthenticatorRequestDelegate* delegate) override {
      test_instance_->UpdateRequestDelegate(nullptr);
      destruction_run_loop_->QuitWhenIdle();
    }

    void UIShown(ChromeAuthenticatorRequestDelegate* delegate) override {
      ui_shown_run_loop_->QuitWhenIdle();
    }

   private:
    raw_ptr<GpmBrowserAuthenticatorBrowserTest> test_instance_;
    std::unique_ptr<base::RunLoop> ui_shown_run_loop_ =
        std::make_unique<base::RunLoop>();
    std::unique_ptr<base::RunLoop> destruction_run_loop_ =
        std::make_unique<base::RunLoop>();
  };

  class ModelObserver : public AuthenticatorRequestDialogModel::Observer {
   public:
    ModelObserver(AuthenticatorRequestDialogModel* model,
                  std::vector<Step>* observed_steps)
        : model_(model), observed_steps_(observed_steps) {
      model_->observers.AddObserver(this);
    }

    ~ModelObserver() override {
      if (model_) {
        model_->observers.RemoveObserver(this);
      }
    }

    void SetStepToObserve(Step step) {
      ASSERT_FALSE(run_loop_);
      step_ = step;
      run_loop_ = std::make_unique<base::RunLoop>();
    }

    void WaitForStep() {
      if (model_ && model_->step() == step_) {
        run_loop_.reset();
        return;
      }
      ASSERT_TRUE(run_loop_);
      run_loop_->Run();
      if (step_ != Step::kClosed) {
        ASSERT_TRUE(model_);
        EXPECT_EQ(step_, model_->step());
      }
      run_loop_.reset();
    }

    void OnStepTransition() override {
      observed_steps_->push_back(model_->step());
      if (run_loop_ && step_ == model_->step()) {
        run_loop_->QuitWhenIdle();
      }
    }

    void OnModelDestroyed(AuthenticatorRequestDialogModel* model) override {
      model_ = nullptr;
      if (run_loop_) {
        run_loop_->QuitWhenIdle();
      }
    }

   private:
    raw_ptr<AuthenticatorRequestDialogModel> model_;
    raw_ptr<std::vector<Step>> observed_steps_;
    Step step_ = Step::kNotStarted;
    std::unique_ptr<base::RunLoop> run_loop_;
  };

  GpmBrowserAuthenticatorBrowserTest() {
    scoped_feature_list_.InitWithFeatures(
        {device::kWebAuthnLocalGpmPasskeys,
         trusted_vault::kTrustedVaultSharedRecoveryFactorsAndEncryption},
        {});
  }

  void SetUpOnMainThread() override {
    EnclaveAuthenticatorTestBase::SetUpOnMainThread();
    delegate_observer_ = std::make_unique<DelegateObserver>(this);
    ChromeAuthenticatorRequestDelegate::SetGlobalObserverForTesting(
        delegate_observer_.get());
    ASSERT_TRUE(ui_test_utils::NavigateToURL(
        browser(), https_server_.GetURL("www.example.com", "/title1.html")));
  }

  void TearDownOnMainThread() override {
    ChromeAuthenticatorRequestDelegate::SetGlobalObserverForTesting(nullptr);
    mock_pin_service_ = nullptr;
    model_observer_.reset();
    delegate_observer_.reset();
    EnclaveAuthenticatorTestBase::TearDownOnMainThread();
  }

  void UpdateRequestDelegate(ChromeAuthenticatorRequestDelegate* delegate) {
    request_delegate_ = delegate;
    if (request_delegate_) {
      observed_steps_.clear();
      model_observer_ =
          std::make_unique<ModelObserver>(dialog_model(), &observed_steps_);
    } else {
      model_observer_.reset();
    }
  }

  void SetUpMockGpmPinService() {
    mock_pin_service_ =
        static_cast<testing::NiceMock<webauthn::MockGpmPinService>*>(
            webauthn::GpmPinServiceFactory::GetInstance()
                ->SetTestingFactoryAndUse(
                    browser()->GetProfile(),
                    base::BindRepeating([](content::BrowserContext*)
                                            -> std::unique_ptr<KeyedService> {
                      return std::make_unique<
                          testing::NiceMock<webauthn::MockGpmPinService>>();
                    })));
    ASSERT_TRUE(mock_pin_service_);
  }

  void ExpectFetchPinState(
      std::optional<webauthn::GpmPinService::PinState> state) {
    EXPECT_CALL(*mock_pin_service_, FetchPinState(testing::_, testing::_))
        .WillRepeatedly([state](const CoreAccountInfo&,
                                webauthn::GpmPinService::PinStateCallback cb) {
          base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
              FROM_HERE, base::BindOnce(std::move(cb), state));
        });
  }

  void ExpectVerifyPin(std::string expected_pin,
                       webauthn::GpmPinService::VerifyPinResult result,
                       int remaining_attempts = 5) {
    EXPECT_CALL(*mock_pin_service_,
                VerifyPin(testing::_, testing::_, testing::_))
        .WillOnce([expected_pin = std::move(expected_pin), result,
                   remaining_attempts](
                      const CoreAccountInfo&, webauthn::GpmPin pin,
                      webauthn::GpmPinService::VerifyPinCallback cb) {
          EXPECT_EQ(pin->value(), expected_pin);
          base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
              FROM_HERE,
              base::BindOnce(std::move(cb), result, remaining_attempts));
        })
        .RetiresOnSaturation();
  }

  void ExpectSetPin(std::string expected_pin, bool success) {
    EXPECT_CALL(*mock_pin_service_, SetPin(testing::_, testing::_, testing::_))
        .WillOnce([expected_pin = std::move(expected_pin), success](
                      const CoreAccountInfo&, webauthn::GpmPin pin,
                      webauthn::GpmPinService::SetPinCallback cb) {
          EXPECT_EQ(pin->value(), expected_pin);
          base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
              FROM_HERE, base::BindOnce(std::move(cb), success));
        });
  }

  void StorePasskeysVaultKeys(
      base::span<const uint8_t> key = kSecurityDomainSecret) {
    trusted_vault::TrustedVaultClient* client =
        TrustedVaultServiceFactory::GetForProfile(browser()->GetProfile())
            ->GetTrustedVaultClient(trusted_vault::SecurityDomainId::kPasskeys);
    ASSERT_TRUE(client);
    client->StoreKeys(kSyncGaiaId, {base::ToVector(key)}, kSecretVersion,
                      std::nullopt);
  }

  size_t GetExamplePasskeyCount() {
    return passkey_model()
        .GetPasskeys("www.example.com",
                     webauthn::PasskeyModel::ShadowedCredentials::kExclude)
        .size();
  }

  ChromeAuthenticatorRequestDelegate* request_delegate() {
    return request_delegate_;
  }
  DelegateObserver* delegate_observer() { return delegate_observer_.get(); }
  AuthenticatorRequestDialogModel* dialog_model() {
    return request_delegate_->dialog_model();
  }
  ModelObserver* model_observer() { return model_observer_.get(); }
  const std::vector<Step>& observed_steps() const { return observed_steps_; }
  content::WebContents* active_web_contents() {
    return browser()->tab_strip_model()->GetActiveWebContents();
  }

 protected:
  webauthn::ScopedLocalUserVerificationOverride local_uv_override_{
      /*supported=*/true};

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  std::unique_ptr<DelegateObserver> delegate_observer_;
  std::unique_ptr<ModelObserver> model_observer_;
  std::vector<Step> observed_steps_;
  raw_ptr<ChromeAuthenticatorRequestDelegate> request_delegate_;
  raw_ptr<testing::NiceMock<webauthn::MockGpmPinService>> mock_pin_service_;
};

// Create a passkey with GpmBrowserAuthenticator when vault keys are cached.
IN_PROC_BROWSER_TEST_F(GpmBrowserAuthenticatorBrowserTest, MakeCredential) {
  StorePasskeysVaultKeys();
  SetTrustedVaultRecoverable();

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kMakeCredentialUvRequired);
  delegate_observer()->WaitForUI();

  ASSERT_TRUE(request_delegate()->gpm_browser_controller_for_testing());
  EXPECT_FALSE(request_delegate()->enclave_controller_for_testing());

  model_observer()->SetStepToObserve(Step::kGPMCreatePasskey);
  model_observer()->WaitForStep();
  dialog_model()->OnGPMCreationConfirmed();

  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: uv=true\"");
  EXPECT_EQ(local_uv_override_.verify_call_count(), 1);
  EXPECT_EQ(GetExamplePasskeyCount(), 1u);
}

// Creating a passkey with uv=discouraged should skip local user verification.
IN_PROC_BROWSER_TEST_F(GpmBrowserAuthenticatorBrowserTest,
                       MakeCredentialUvDiscouraged) {
  SetBiometricsEnabled(true);
  StorePasskeysVaultKeys();
  SetTrustedVaultRecoverable();

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kMakeCredentialUvDiscouraged);
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(Step::kGPMCreatePasskey);
  model_observer()->WaitForStep();
  dialog_model()->OnGPMCreationConfirmed();

  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: uv=false\"");
  EXPECT_EQ(local_uv_override_.verify_call_count(), 0);
  EXPECT_EQ(GetExamplePasskeyCount(), 1u);
}

// Failing local user verification should abort creation with NotAllowedError.
IN_PROC_BROWSER_TEST_F(GpmBrowserAuthenticatorBrowserTest,
                       MakeCredentialSystemUvFailed) {
  webauthn::ScopedLocalUserVerificationOverride failed_uv(
      /*supported=*/true, /*verify_result=*/false);
  StorePasskeysVaultKeys();
  SetTrustedVaultRecoverable();

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kMakeCredentialUvRequired);
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(Step::kGPMCreatePasskey);
  model_observer()->WaitForStep();
  dialog_model()->OnGPMCreationConfirmed();

  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_TRUE(script_result.starts_with("\"error NotAllowedError:"));
  EXPECT_EQ(failed_uv.verify_call_count(), 1);
  EXPECT_EQ(GetExamplePasskeyCount(), 0u);
}

// Failing local user verification should abort assertion with NotAllowedError.
IN_PROC_BROWSER_TEST_F(GpmBrowserAuthenticatorBrowserTest,
                       GetAssertionSystemUvFailed) {
  webauthn::ScopedLocalUserVerificationOverride failed_uv(
      /*supported=*/true, /*verify_result=*/false);
  AddTestPasskeyToModel();
  StorePasskeysVaultKeys();

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kGetAssertionUvRequired);
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(Step::kSelectPriorityMechanism);
  model_observer()->WaitForStep();
  dialog_model()->OnUserConfirmedPriorityMechanism();

  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_TRUE(script_result.starts_with("\"error NotAllowedError:"));
  EXPECT_EQ(failed_uv.verify_call_count(), 1);
}

// Requiring local UV when unsupported should show kGPMError on creation.
IN_PROC_BROWSER_TEST_F(GpmBrowserAuthenticatorBrowserTest,
                       MakeCredentialUvRequiredUnsupported) {
  webauthn::ScopedLocalUserVerificationOverride unsupported_uv(
      /*supported=*/false);
  StorePasskeysVaultKeys();
  SetTrustedVaultRecoverable();

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kMakeCredentialUvRequired);
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(Step::kGPMError);
  model_observer()->WaitForStep();
  EXPECT_EQ(unsupported_uv.verify_call_count(), 0);

  dialog_model()->CancelAuthenticatorRequest();
  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_THAT(script_result, testing::HasSubstr("NotAllowedError"));
  EXPECT_EQ(GetExamplePasskeyCount(), 0u);
}

// Requiring local UV when unsupported should show kGPMError on assertion.
IN_PROC_BROWSER_TEST_F(GpmBrowserAuthenticatorBrowserTest,
                       GetAssertionUvRequiredUnsupported) {
  webauthn::ScopedLocalUserVerificationOverride unsupported_uv(
      /*supported=*/false);
  AddTestPasskeyToModel();
  StorePasskeysVaultKeys();

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kGetAssertionUvRequired);
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(Step::kSelectPriorityMechanism);
  model_observer()->WaitForStep();

  model_observer()->SetStepToObserve(Step::kGPMError);
  dialog_model()->OnUserConfirmedPriorityMechanism();
  model_observer()->WaitForStep();
  EXPECT_EQ(unsupported_uv.verify_call_count(), 0);

  dialog_model()->CancelAuthenticatorRequest();
  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_THAT(script_result, testing::HasSubstr("NotAllowedError"));
}

// Creating and asserting a passkey without local OS UV should verify the GPM
// PIN, retry on an incorrect attempt, and set UV=true on success.
IN_PROC_BROWSER_TEST_F(GpmBrowserAuthenticatorBrowserTest,
                       MakeCredentialAndGetAssertionWithGpmPin) {
  webauthn::ScopedLocalUserVerificationOverride unsupported_uv(
      /*supported=*/false);
  SetUpMockGpmPinService();
  StorePasskeysVaultKeys();
  SetTrustedVaultRecoverable();
  ExpectFetchPinState(webauthn::GpmPinService::PinState{
      .availability = webauthn::GpmPinAvailability::kGpmPinSetAndUsable,
      .is_arbitrary = false,
  });

  content::WebContents* web_contents = active_web_contents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kMakeCredentialUvRequired);
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(Step::kGPMCreatePasskey);
  model_observer()->WaitForStep();

  model_observer()->SetStepToObserve(Step::kGPMEnterPin);
  dialog_model()->OnGPMCreationConfirmed();
  model_observer()->WaitForStep();
  EXPECT_EQ(dialog_model()->gpm_pin_remaining_attempts_, std::nullopt);

  ExpectVerifyPin("000000",
                  webauthn::GpmPinService::VerifyPinResult::kIncorrectPin,
                  /*remaining_attempts=*/4);
  dialog_model()->OnGPMPinEntered(u"000000");
  EXPECT_TRUE(dialog_model()->ui_disabled_);
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return dialog_model()->gpm_pin_remaining_attempts_ == 4; }));
  EXPECT_EQ(dialog_model()->step(), Step::kGPMEnterPin);
  EXPECT_FALSE(dialog_model()->ui_disabled_);

  ExpectVerifyPin("123456", webauthn::GpmPinService::VerifyPinResult::kSuccess);
  dialog_model()->OnGPMPinEntered(u"123456");
  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: uv=true\"");
  EXPECT_EQ(GetExamplePasskeyCount(), 1u);
  delegate_observer()->WaitForDelegateDestruction();

  // Assert the newly created passkey via GPM PIN.
  content::ExecuteScriptAsync(web_contents, kGetAssertionUvRequired);
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(Step::kSelectPriorityMechanism);
  model_observer()->WaitForStep();

  model_observer()->SetStepToObserve(Step::kGPMEnterPin);
  dialog_model()->OnUserConfirmedPriorityMechanism();
  model_observer()->WaitForStep();

  ExpectVerifyPin("123456", webauthn::GpmPinService::VerifyPinResult::kSuccess);
  dialog_model()->OnGPMPinEntered(u"123456");
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: uv=true\"");
}

// Selecting a passkey with a locked GPM PIN should allow resetting the PIN via
// GAIA reauth and completing the assertion with UV=true.
IN_PROC_BROWSER_TEST_F(GpmBrowserAuthenticatorBrowserTest,
                       GetAssertionWithLockedGpmPinChangesPin) {
  webauthn::ScopedLocalUserVerificationOverride unsupported_uv(
      /*supported=*/false);
  SetUpMockGpmPinService();
  AddTestPasskeyToModel();
  StorePasskeysVaultKeys();
  ExpectFetchPinState(webauthn::GpmPinService::PinState{
      .availability = webauthn::GpmPinAvailability::kGpmPinSetButNotUsable,
      .is_arbitrary = false,
  });

  content::WebContents* web_contents = active_web_contents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kGetAssertionUvRequired);
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(Step::kSelectPriorityMechanism);
  model_observer()->WaitForStep();

  model_observer()->SetStepToObserve(Step::kGPMLockedPin);
  dialog_model()->OnUserConfirmedPriorityMechanism();
  model_observer()->WaitForStep();

  model_observer()->SetStepToObserve(Step::kGPMReauthForPinReset);
  dialog_model()->OnGPMForgotPinPressed();
  model_observer()->WaitForStep();

  model_observer()->SetStepToObserve(Step::kGPMChangePin);
  dialog_model()->OnGPMReauthComplete("rapt-token");
  model_observer()->WaitForStep();

  ExpectSetPin("654321", /*success=*/true);
  dialog_model()->OnGPMPinEntered(u"654321");
  EXPECT_TRUE(dialog_model()->ui_disabled_);
  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: uv=true\"");
}

// Asserting with uv=preferred should do UV only when biometrics are enabled.
IN_PROC_BROWSER_TEST_F(GpmBrowserAuthenticatorBrowserTest,
                       GetAssertionUvPreferred) {
  AddTestPasskeyToModel();
  StorePasskeysVaultKeys();
  SetBiometricsEnabled(false);

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kGetAssertionUvPreferred);
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(Step::kSelectPriorityMechanism);
  model_observer()->WaitForStep();
  dialog_model()->OnUserConfirmedPriorityMechanism();

  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: uv=false\"");
  EXPECT_EQ(local_uv_override_.verify_call_count(), 0);

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
  delegate_observer()->WaitForDelegateDestruction();
  SetBiometricsEnabled(true);
  content::ExecuteScriptAsync(web_contents, kGetAssertionUvPreferred);
  delegate_observer()->WaitForUI();
#if BUILDFLAG(IS_MAC)
  model_observer()->SetStepToObserve(Step::kGPMTouchID);
  model_observer()->WaitForStep();
  EXPECT_EQ(local_uv_override_.verify_call_count(), 0);
  dialog_model()->OnGPMTouchIDComplete(true);
#else
  model_observer()->SetStepToObserve(Step::kSelectPriorityMechanism);
  model_observer()->WaitForStep();
  dialog_model()->OnUserConfirmedPriorityMechanism();
#endif

  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: uv=true\"");
#if BUILDFLAG(IS_MAC)
  EXPECT_EQ(local_uv_override_.verify_call_count(), 0);
#else
  EXPECT_EQ(local_uv_override_.verify_call_count(), 1);
#endif
#endif
}

#if BUILDFLAG(IS_MAC)
// Falling back from macOS Touch ID should complete via system UV.
IN_PROC_BROWSER_TEST_F(GpmBrowserAuthenticatorBrowserTest,
                       MacTouchIdSheetFallbackToSystemUv) {
  SetBiometricsEnabled(true);
  AddTestPasskeyToModel();
  StorePasskeysVaultKeys();

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kGetAssertionUvPreferred);
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(Step::kGPMTouchID);
  model_observer()->WaitForStep();
  EXPECT_EQ(local_uv_override_.verify_call_count(), 0);

  // Trigger the password fallback from the Touch ID sheet.
  dialog_model()->OnGPMTouchIDComplete(false);

  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: uv=true\"");
  EXPECT_EQ(local_uv_override_.verify_call_count(), 1);
}

// Requesting biometrics in a macOS PWA should bypass Touch ID for system UV.
IN_PROC_BROWSER_TEST_F(GpmBrowserAuthenticatorBrowserTest,
                       MacBiometricsInPwaUsesSystemUv) {
  BrowserWindowInterface* app_browser =
      CreateBrowserWindow(BrowserWindowCreateParams::CreateForApp(
          "appname", /*trusted_source=*/true, gfx::Rect(0, 0, 500, 500),
          browser()->GetProfile(),
          /*user_gesture=*/true));
  ASSERT_EQ(app_browser->GetType(), BrowserWindowInterface::Type::TYPE_APP);
  app_browser->GetWindow()->Show();
  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      app_browser, https_server_.GetURL("www.example.com", "/title1.html"),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));
  content::WebContents* web_contents =
      app_browser->GetTabStripModel()->GetActiveWebContents();

  SetBiometricsEnabled(true);
  AddTestPasskeyToModel();
  StorePasskeysVaultKeys();

  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kGetAssertionUvRequired);

  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: uv=true\"");
  EXPECT_EQ(local_uv_override_.verify_call_count(), 1);
  EXPECT_FALSE(std::ranges::contains(observed_steps(), Step::kGPMTouchID));
}
#endif  // BUILDFLAG(IS_MAC)

// Enclave-registered users should use GPMEnclaveController in kNewUsersOnly.
IN_PROC_BROWSER_TEST_F(GpmBrowserAuthenticatorBrowserTest,
                       RegisteredEnclaveUserUsesEnclaveController) {
  base::test::TestFuture<bool> setup_future;
  enclave_manager().SetupWithPIN("123456", setup_future.GetCallback());
  ASSERT_TRUE(setup_future.Get());

  base::RunLoop write_loop;
  if (enclave_manager().RunWhenStoppedForTesting(write_loop.QuitClosure())) {
    write_loop.Run();
  }
  enclave_manager().ResetForTesting();
  ASSERT_FALSE(enclave_manager().IsLoaded());

  SetTrustedVaultRecoverable();

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kMakeCredentialUvRequired);
  delegate_observer()->WaitForUI();

  EXPECT_TRUE(enclave_manager().IsLoaded());
  EXPECT_TRUE(enclave_manager().IsRegistered());
  EXPECT_TRUE(request_delegate()->enclave_controller_for_testing());
  EXPECT_FALSE(request_delegate()->gpm_browser_controller_for_testing());

  model_observer()->SetStepToObserve(Step::kGPMCreatePasskey);
  model_observer()->WaitForStep();
  dialog_model()->OnGPMCreationConfirmed();

  model_observer()->SetStepToObserve(Step::kGPMEnterPin);
  model_observer()->WaitForStep();
  dialog_model()->OnGPMPinEntered(u"123456");

  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: uv=true\"");
  EXPECT_EQ(GetExamplePasskeyCount(), 1u);
}

// Create and assert a GPM passkey with the PRF extension.
IN_PROC_BROWSER_TEST_F(GpmBrowserAuthenticatorBrowserTest,
                       MakeCredentialThenGetAssertionWithPrf) {
  StorePasskeysVaultKeys();
  SetTrustedVaultRecoverable();

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kMakeCredentialWithPrf);
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(Step::kGPMCreatePasskey);
  model_observer()->WaitForStep();
  dialog_model()->OnGPMCreationConfirmed();

  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"prf enabled=true\"");
  ASSERT_EQ(GetExamplePasskeyCount(), 1u);

  content::ExecuteScriptAsync(web_contents, kGetAssertionWithPrf);
  delegate_observer()->WaitForUI();
  model_observer()->SetStepToObserve(Step::kSelectPriorityMechanism);
  model_observer()->WaitForStep();
  dialog_model()->OnUserConfirmedPriorityMechanism();

  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"prf: OK\"");
}

#if BUILDFLAG(IS_WIN)
// Creating and asserting a GPM passkey should work when the native Windows
// WebAuthn API (`webauthn.dll`) is available, even though
// `FidoRequestHandlerBase::InitDiscoveries()` clears `kInternal` from
// `available_transports`.
IN_PROC_BROWSER_TEST_F(GpmBrowserAuthenticatorBrowserTest,
                       MakeCredentialAndGetAssertionWithWinWebAuthnApi) {
  fake_webauthn_dll_->set_available(true);
  fake_webauthn_dll_->set_is_uvpaa(true);
  fake_webauthn_dll_->set_supports_silent_discovery(true);
  StorePasskeysVaultKeys();
  SetTrustedVaultRecoverable();

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kMakeCredentialWithPrf);
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(Step::kGPMCreatePasskey);
  model_observer()->WaitForStep();
  EXPECT_TRUE(std::ranges::any_of(
      dialog_model()->mechanisms,
      [](const AuthenticatorRequestDialogModel::Mechanism& m) {
        return std::holds_alternative<
            AuthenticatorRequestDialogModel::Mechanism::WindowsAPI>(m.type);
      }));
  dialog_model()->OnGPMCreationConfirmed();

  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"prf enabled=true\"");
  ASSERT_EQ(GetExamplePasskeyCount(), 1u);

  content::ExecuteScriptAsync(web_contents, kGetAssertionWithPrf);
  delegate_observer()->WaitForUI();
  model_observer()->SetStepToObserve(Step::kSelectPriorityMechanism);
  model_observer()->WaitForStep();
  EXPECT_TRUE(std::ranges::any_of(
      dialog_model()->mechanisms,
      [](const AuthenticatorRequestDialogModel::Mechanism& m) {
        return std::holds_alternative<
            AuthenticatorRequestDialogModel::Mechanism::WindowsAPI>(m.type);
      }));
  dialog_model()->OnUserConfirmedPriorityMechanism();

  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"prf: OK\"");
}
#endif  // BUILDFLAG(IS_WIN)

// Sign an assertion for an existing GPM passkey using cached vault keys.
IN_PROC_BROWSER_TEST_F(GpmBrowserAuthenticatorBrowserTest,
                       GetAssertionExistingPasskey) {
  AddTestPasskeyToModel();
  StorePasskeysVaultKeys();

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kGetAssertionUvRequired);
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(Step::kSelectPriorityMechanism);
  model_observer()->WaitForStep();
  dialog_model()->OnUserConfirmedPriorityMechanism();

  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: uv=true\"");
  EXPECT_EQ(local_uv_override_.verify_call_count(), 1);
}

// Creating a passkey without cached keys should recover the security domain.
IN_PROC_BROWSER_TEST_F(GpmBrowserAuthenticatorBrowserTest,
                       RecoveryMakeCredential) {
  SetTrustedVaultRecoverable();

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kMakeCredentialUvRequired);
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(Step::kGPMTrustThisComputerCreation);
  model_observer()->WaitForStep();

  model_observer()->SetStepToObserve(Step::kGPMRecoverSecurityDomain);
  dialog_model()->OnGPMTrustThisComputer();
  model_observer()->WaitForStep();

  StorePasskeysVaultKeys();

  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: uv=true\"");
  EXPECT_EQ(local_uv_override_.verify_call_count(), 0);
  EXPECT_EQ(GetExamplePasskeyCount(), 1u);
}

// Asserting a passkey without cached keys should recover the security domain.
IN_PROC_BROWSER_TEST_F(GpmBrowserAuthenticatorBrowserTest,
                       RecoveryGetAssertion) {
  AddTestPasskeyToModel();
  SetTrustedVaultRecoverable();

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kGetAssertionUvRequired);
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(Step::kSelectPriorityMechanism);
  model_observer()->WaitForStep();

  model_observer()->SetStepToObserve(Step::kGPMTrustThisComputerAssertion);
  dialog_model()->OnUserConfirmedPriorityMechanism();
  model_observer()->WaitForStep();

  model_observer()->SetStepToObserve(Step::kGPMRecoverSecurityDomain);
  dialog_model()->OnGPMTrustThisComputer();
  model_observer()->WaitForStep();

  StorePasskeysVaultKeys();

  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: uv=true\"");
  EXPECT_EQ(local_uv_override_.verify_call_count(), 0);
}

// Creating a passkey excluded by the RP should fail with InvalidStateError.
IN_PROC_BROWSER_TEST_F(GpmBrowserAuthenticatorBrowserTest,
                       CreatingDuplicateGivesInvalidStateError) {
  StorePasskeysVaultKeys();
  SetTrustedVaultRecoverable();

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kMakeCredentialUvRequired);
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(Step::kGPMCreatePasskey);
  model_observer()->WaitForStep();
  dialog_model()->OnGPMCreationConfirmed();

  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: uv=true\"");
  delegate_observer()->WaitForDelegateDestruction();

  const std::vector<sync_pb::WebauthnCredentialSpecifics> passkeys =
      passkey_model().GetPasskeys(
          "www.example.com",
          webauthn::PasskeyModel::ShadowedCredentials::kExclude);
  ASSERT_EQ(passkeys.size(), 1u);

  SetTrustedVaultRecoverable();
  content::ExecuteScriptAsync(
      web_contents, base::ReplaceStringPlaceholders(
                        kMakeCredentialWithExcludedCredential,
                        {base::Base64Encode(passkeys[0].credential_id())},
                        /*offsets=*/nullptr));
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(Step::kGPMCreatePasskey);
  model_observer()->WaitForStep();
  dialog_model()->OnGPMCreationConfirmed();

  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_THAT(script_result, testing::HasSubstr("InvalidStateError"));
  EXPECT_EQ(GetExamplePasskeyCount(), 1u);
}

// Requesting only unsupported algorithms should show kMissingCapability.
IN_PROC_BROWSER_TEST_F(GpmBrowserAuthenticatorBrowserTest,
                       MakeCredentialUnsupportedAlgorithm) {
  StorePasskeysVaultKeys();
  SetTrustedVaultRecoverable();

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents,
                              kMakeCredentialUnsupportedAlgorithm);
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(Step::kGPMCreatePasskey);
  model_observer()->WaitForStep();

  model_observer()->SetStepToObserve(Step::kMissingCapability);
  dialog_model()->OnGPMCreationConfirmed();
  model_observer()->WaitForStep();

  dialog_model()->CancelAuthenticatorRequest();
  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_THAT(script_result, testing::HasSubstr("NotAllowedError"));
  EXPECT_EQ(GetExamplePasskeyCount(), 0u);
}

// Specifying allowCredentials should offer only matching GPM passkeys.
IN_PROC_BROWSER_TEST_F(GpmBrowserAuthenticatorBrowserTest,
                       GetAssertionWithAllowList) {
  StorePasskeysVaultKeys();

  const std::vector<uint8_t> kUserId1 = {1};
  const std::vector<uint8_t> kUserId2 = {2};
  const trusted_vault::TrustedVaultKeyAndVersion kTrustedVaultKey(
      base::ToVector(kSecurityDomainSecret), kSecretVersion);
  auto [passkey1, public_key1] =
      webauthn::passkey_model_utils::GeneratePasskeyAndEncryptSecrets(
          "www.example.com",
          webauthn::PasskeyModel::UserEntity(kUserId1, "ruby", "Ruby"),
          kTrustedVaultKey,
          /*device_authorization_key=*/std::nullopt,
          webauthn::passkey_model_utils::ExtensionInputData(),
          /*extension_output_data=*/nullptr,
          device::CoseAlgorithmIdentifier::kEs256);
  auto [passkey2, public_key2] =
      webauthn::passkey_model_utils::GeneratePasskeyAndEncryptSecrets(
          "www.example.com",
          webauthn::PasskeyModel::UserEntity(kUserId2, "yang", "Yang"),
          kTrustedVaultKey,
          /*device_authorization_key=*/std::nullopt,
          webauthn::passkey_model_utils::ExtensionInputData(),
          /*extension_output_data=*/nullptr,
          device::CoseAlgorithmIdentifier::kEs256);
  passkey_model().AddNewPasskeyForTesting(passkey1);
  passkey_model().AddNewPasskeyForTesting(passkey2);

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(
      web_contents,
      base::ReplaceStringPlaceholders(
          kGetAssertionWithAllowList,
          {base::Base64Encode(passkey1.credential_id())}, /*offsets=*/nullptr));
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(Step::kSelectPriorityMechanism);
  model_observer()->WaitForStep();

  std::optional<size_t> matched_index;
  for (size_t i = 0; i < dialog_model()->mechanisms.size(); ++i) {
    if (const auto* cred =
            std::get_if<AuthenticatorRequestDialogModel::Mechanism::Credential>(
                &dialog_model()->mechanisms[i].type)) {
      EXPECT_FALSE(matched_index.has_value());
      EXPECT_EQ((*cred)->user_id, kUserId1);
      matched_index = i;
    }
  }
  ASSERT_TRUE(matched_index.has_value());
  EXPECT_EQ(dialog_model()->priority_mechanism_index, matched_index);

  dialog_model()->OnUserConfirmedPriorityMechanism();

  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: OK\"");
}

// Getting an assertion with uv=discouraged should prompt without local UV.
IN_PROC_BROWSER_TEST_F(GpmBrowserAuthenticatorBrowserTest,
                       GetAssertionUvDiscouraged) {
  SetBiometricsEnabled(true);
  AddTestPasskeyToModel();
  StorePasskeysVaultKeys();

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(
      web_contents,
      base::ReplaceStringPlaceholders(
          kGetAssertionWithAllowListAndInternalTransport,
          {base::Base64Encode(TestProtobufCredId())}, /*offsets=*/nullptr));
  delegate_observer()->WaitForUI();

  // Even with a single matching internal credential and uv=discouraged, the
  // request must stop for user confirmation rather than signing silently.
  model_observer()->SetStepToObserve(Step::kSelectPriorityMechanism);
  model_observer()->WaitForStep();

  dialog_model()->OnUserConfirmedPriorityMechanism();

  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: uv=false\"");
  EXPECT_EQ(local_uv_override_.verify_call_count(), 0);
}

// Failing to decrypt a passkey with stored vault keys should show kGPMError.
IN_PROC_BROWSER_TEST_F(GpmBrowserAuthenticatorBrowserTest,
                       GetAssertionDecryptionFailureShowsError) {
  AddTestPasskeyToModel();
  StorePasskeysVaultKeys(std::vector<uint8_t>(32, 0xAB));

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kGetAssertionUvRequired);
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(Step::kSelectPriorityMechanism);
  model_observer()->WaitForStep();

  model_observer()->SetStepToObserve(Step::kGPMError);
  dialog_model()->OnUserConfirmedPriorityMechanism();
  model_observer()->WaitForStep();

  dialog_model()->CancelAuthenticatorRequest();
  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_THAT(script_result, testing::HasSubstr("NotAllowedError"));
}

// Creating passkeys in Incognito should work via recovery and cached keys.
IN_PROC_BROWSER_TEST_F(GpmBrowserAuthenticatorBrowserTest,
                       IncognitoModeMakeCredential) {
  BrowserWindowInterface* otr_browser = OpenURLOffTheRecord(
      browser()->GetProfile(),
      https_server_.GetURL("www.example.com", "/title1.html"));
  content::WebContents* web_contents =
      otr_browser->GetTabStripModel()->GetActiveWebContents();
  SetTrustedVaultRecoverable(kSecretVersion,
                             web_contents->GetPrimaryMainFrame());

  // First create via recovery flow in Incognito.
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kMakeCredentialUvRequired);
  delegate_observer()->WaitForUI();

  EXPECT_TRUE(dialog_model()->is_off_the_record);
  ASSERT_TRUE(request_delegate()->gpm_browser_controller_for_testing());
  EXPECT_FALSE(request_delegate()->enclave_controller_for_testing());

  model_observer()->SetStepToObserve(Step::kGPMTrustThisComputerCreation);
  model_observer()->WaitForStep();

  model_observer()->SetStepToObserve(Step::kGPMRecoverSecurityDomain);
  dialog_model()->OnGPMTrustThisComputer();
  model_observer()->WaitForStep();

  StorePasskeysVaultKeys();

  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: uv=true\"");
  EXPECT_EQ(GetExamplePasskeyCount(), 1u);
  delegate_observer()->WaitForDelegateDestruction();

  // Second create with keys already stored on the original profile.
  SetTrustedVaultRecoverable(kSecretVersion,
                             web_contents->GetPrimaryMainFrame());
  content::ExecuteScriptAsync(web_contents, kMakeCredentialUvRequired);
  delegate_observer()->WaitForUI();

  EXPECT_TRUE(dialog_model()->is_off_the_record);
  model_observer()->SetStepToObserve(Step::kGPMCreatePasskey);
  model_observer()->WaitForStep();
  dialog_model()->OnGPMCreationConfirmed();

  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: uv=true\"");
  EXPECT_EQ(
      passkey_model()
          .GetPasskeys("www.example.com",
                       webauthn::PasskeyModel::ShadowedCredentials::kInclude)
          .size(),
      2u);
}

// Asserting a passkey in Incognito should recover vault keys and succeed.
IN_PROC_BROWSER_TEST_F(GpmBrowserAuthenticatorBrowserTest,
                       IncognitoModeGetAssertion) {
  AddTestPasskeyToModel();
  BrowserWindowInterface* otr_browser = OpenURLOffTheRecord(
      browser()->GetProfile(),
      https_server_.GetURL("www.example.com", "/title1.html"));
  content::WebContents* web_contents =
      otr_browser->GetTabStripModel()->GetActiveWebContents();
  SetTrustedVaultRecoverable(kSecretVersion,
                             web_contents->GetPrimaryMainFrame());

  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kGetAssertionUvRequired);
  delegate_observer()->WaitForUI();

  EXPECT_TRUE(dialog_model()->is_off_the_record);
  ASSERT_TRUE(request_delegate()->gpm_browser_controller_for_testing());
  EXPECT_FALSE(request_delegate()->enclave_controller_for_testing());

  model_observer()->SetStepToObserve(Step::kSelectPriorityMechanism);
  model_observer()->WaitForStep();

  model_observer()->SetStepToObserve(Step::kGPMTrustThisComputerAssertion);
  dialog_model()->OnUserConfirmedPriorityMechanism();
  model_observer()->WaitForStep();

  model_observer()->SetStepToObserve(Step::kGPMRecoverSecurityDomain);
  dialog_model()->OnGPMTrustThisComputer();
  model_observer()->WaitForStep();

  StorePasskeysVaultKeys();

  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: uv=true\"");
}

class GpmBrowserAuthenticatorAllUsersBrowserTest
    : public GpmBrowserAuthenticatorBrowserTest {
 public:
  GpmBrowserAuthenticatorAllUsersBrowserTest() {
    scoped_feature_list_.InitAndEnableFeatureWithParameters(
        device::kWebAuthnLocalGpmPasskeys, {{"mode", "all_users"}});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Enclave-registered users should use GpmBrowserAuthenticator in kAllUsers.
IN_PROC_BROWSER_TEST_F(GpmBrowserAuthenticatorAllUsersBrowserTest,
                       RegisteredEnclaveUserUsesBrowserController) {
  SetTrustedVaultRecoverable();
  WaitForEnclaveLoaded();
  SimulateTrustedVaultKeyRetrieval(/*with_store_keys_lock=*/true);
  base::test::TestFuture<bool> add_future;
  enclave_manager().AddDeviceAndPINToAccount(
      "123456", /*previous_pin_public_key=*/std::nullopt,
      add_future.GetCallback());
  ASSERT_TRUE(add_future.Get());
  ASSERT_TRUE(enclave_manager().IsRegistered());
  ASSERT_TRUE(enclave_manager().IsReady());

  StorePasskeysVaultKeys();

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kMakeCredentialUvRequired);
  delegate_observer()->WaitForUI();

  EXPECT_TRUE(request_delegate()->gpm_browser_controller_for_testing());
  EXPECT_FALSE(request_delegate()->enclave_controller_for_testing());

  model_observer()->SetStepToObserve(Step::kGPMCreatePasskey);
  model_observer()->WaitForStep();
  dialog_model()->OnGPMCreationConfirmed();

  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: uv=true\"");
  EXPECT_EQ(GetExamplePasskeyCount(), 1u);
}

class GpmBrowserAuthenticatorP384BrowserTestBase
    : public GpmBrowserAuthenticatorBrowserTest {
 protected:
  static std::optional<crypto::keypair::PublicKey> ParseResultPublicKey(
      const base::DictValue& result) {
    const std::optional<std::string_view> spki_b64 = result.FindStr("spkiB64");
    if (!spki_b64) {
      return std::nullopt;
    }
    const std::optional<std::vector<uint8_t>> spki =
        base::Base64Decode(*spki_b64);
    if (!spki) {
      return std::nullopt;
    }
    return crypto::keypair::PublicKey::FromSubjectPublicKeyInfo(*spki);
  }

  static bool VerifyAssertionSignature(
      const base::DictValue& result,
      const crypto::keypair::PublicKey& public_key,
      crypto::sign::SignatureKind signature_kind) {
    const std::optional<std::string_view> auth_data_b64 =
        result.FindStr("authDataB64");
    const std::optional<std::string_view> client_data_b64 =
        result.FindStr("clientDataB64");
    const std::optional<std::string_view> sig_b64 = result.FindStr("sigB64");
    if (!auth_data_b64 || !client_data_b64 || !sig_b64) {
      return false;
    }
    std::optional<std::vector<uint8_t>> auth_data =
        base::Base64Decode(*auth_data_b64);
    const std::optional<std::vector<uint8_t>> client_data =
        base::Base64Decode(*client_data_b64);
    const std::optional<std::vector<uint8_t>> signature =
        base::Base64Decode(*sig_b64);
    if (!auth_data || !client_data || !signature) {
      return false;
    }
    const std::array<uint8_t, crypto::hash::kSha256Size> client_data_hash =
        crypto::hash::Sha256(*client_data);
    std::vector<uint8_t> signed_data = std::move(*auth_data);
    signed_data.insert(signed_data.end(), client_data_hash.begin(),
                       client_data_hash.end());
    return crypto::sign::Verify(signature_kind, public_key, signed_data,
                                *signature);
  }

  void AddSyncedP384Passkey() {
    sync_pb::WebauthnCredentialSpecifics passkey;
    passkey.set_sync_id(std::string(16, 's'));
    passkey.set_credential_id(std::string(16, 'c'));
    passkey.set_rp_id("www.example.com");
    passkey.set_user_id(std::string(1, '\0'));
    passkey.set_user_name("foo");
    passkey.set_creation_time(1);
    sync_pb::WebauthnCredentialSpecifics_Encrypted encrypted_data;
    const std::vector<uint8_t> p384_pkcs8 =
        crypto::test::FixedEcP384PrivateKeyForTesting().ToPrivateKeyInfo();
    encrypted_data.set_private_key(p384_pkcs8.data(), p384_pkcs8.size());
    ASSERT_TRUE(
        webauthn::passkey_model_utils::EncryptWebauthnCredentialSpecificsData(
            trusted_vault::TrustedVaultKeyAndVersion(
                base::ToVector(kSecurityDomainSecret), kSecretVersion),
            /*device_authorization_key=*/std::nullopt, encrypted_data,
            &passkey));
    passkey_model().AddNewPasskeyForTesting(passkey);
  }

  base::DictValue EvalWebAuthnResult() {
    const content::EvalJsResult eval_result =
        content::EvalJs(active_web_contents(), "window.webauthnPromise");
    EXPECT_TRUE(eval_result.is_dict());
    return eval_result.is_dict() ? eval_result.ExtractDict().Clone()
                                 : base::DictValue();
  }

  void CreateGpmPasskey(std::string_view pub_key_cred_params,
                        std::string_view user_id = "0") {
    ASSERT_TRUE(content::ExecJs(
        active_web_contents(),
        base::ReplaceStringPlaceholders(
            kMakeCredentialWithParamsReturnKeyInfo,
            {std::string(pub_key_cred_params), std::string(user_id)},
            /*offsets=*/nullptr)));
    delegate_observer()->WaitForUI();
    model_observer()->SetStepToObserve(Step::kGPMCreatePasskey);
    model_observer()->WaitForStep();
  }

  base::DictValue CreateGpmPasskeyAndEvalResult(
      std::string_view pub_key_cred_params,
      std::string_view user_id = "0") {
    CreateGpmPasskey(pub_key_cred_params, user_id);
    dialog_model()->OnGPMCreationConfirmed();
    return EvalWebAuthnResult();
  }

  void StartGpmAssertion() {
    ASSERT_TRUE(
        content::ExecJs(active_web_contents(), kGetAssertionReturnSignature));
    delegate_observer()->WaitForUI();
    model_observer()->SetStepToObserve(Step::kSelectPriorityMechanism);
    model_observer()->WaitForStep();
  }

  base::DictValue GetGpmAssertionAndEvalResult() {
    StartGpmAssertion();
    dialog_model()->OnUserConfirmedPriorityMechanism();
    return EvalWebAuthnResult();
  }

 private:
  static constexpr char kMakeCredentialWithParamsReturnKeyInfo[] = R"((() => {
    const toB64 = (buf) => btoa(String.fromCharCode(...new Uint8Array(buf)));
    window.webauthnPromise = navigator.credentials.create({ publicKey: {
      rp: { name: "www.example.com" },
      user: { id: new Uint8Array([$2]), name: "foo", displayName: "Foo Bar" },
      pubKeyCredParams: $1,
      challenge: new Uint8Array([0]),
      timeout: 10000,
      authenticatorSelection: { userVerification: 'required' },
    }}).then(c => ({
      ok: true,
      alg: c.response.getPublicKeyAlgorithm(),
      spkiB64: toB64(c.response.getPublicKey()),
    }), e => ({ok: false, error: e.toString()}));
  })())";

  static constexpr char kGetAssertionReturnSignature[] = R"((() => {
    const toB64 = (buf) => btoa(String.fromCharCode(...new Uint8Array(buf)));
    window.webauthnPromise = navigator.credentials.get({ publicKey: {
      challenge: new Uint8Array([0]),
      timeout: 10000,
      userVerification: 'required',
      allowCredentials: [],
    }}).then(c => ({
      ok: true,
      authDataB64: toB64(c.response.authenticatorData),
      clientDataB64: toB64(c.response.clientDataJSON),
      sigB64: toB64(c.response.signature),
    }), e => ({ok: false, error: e.toString()}));
  })())";
};

class GpmBrowserAuthenticatorP384BrowserTest
    : public GpmBrowserAuthenticatorP384BrowserTestBase {
 public:
  GpmBrowserAuthenticatorP384BrowserTest() {
    p384_feature_list_.InitWithFeatures(
        {device::kWebAuthnGpmPasskeysP384Create,
         device::kWebAuthnGpmPasskeysP384Assert},
        {});
  }

 private:
  base::test::ScopedFeatureList p384_feature_list_;
};

// Creating and asserting an ES384 passkey should produce a P-384 public key
// and valid ECDSA-SHA384 signature.
IN_PROC_BROWSER_TEST_F(GpmBrowserAuthenticatorP384BrowserTest,
                       MakeCredentialAndGetAssertionP384) {
  StorePasskeysVaultKeys();
  SetTrustedVaultRecoverable();

  const base::DictValue make_result =
      CreateGpmPasskeyAndEvalResult("[{type: 'public-key', alg: -35}]");
  ASSERT_EQ(make_result.FindBool("ok"), true) << make_result.DebugString();
  EXPECT_EQ(make_result.FindInt("alg"),
            static_cast<int>(device::CoseAlgorithmIdentifier::kEs384));
  const std::optional<crypto::keypair::PublicKey> pubkey =
      ParseResultPublicKey(make_result);
  ASSERT_TRUE(pubkey);
  EXPECT_TRUE(pubkey->IsEcP384());
  delegate_observer()->WaitForDelegateDestruction();

  const base::DictValue get_result = GetGpmAssertionAndEvalResult();
  ASSERT_EQ(get_result.FindBool("ok"), true) << get_result.DebugString();
  EXPECT_TRUE(VerifyAssertionSignature(get_result, *pubkey,
                                       crypto::sign::ECDSA_SHA384));
}

// Creating passkeys should select the first supported algorithm in the RP's
// preference order.
IN_PROC_BROWSER_TEST_F(GpmBrowserAuthenticatorP384BrowserTest,
                       MakeCredentialPreferenceOrder) {
  StorePasskeysVaultKeys();

  const struct {
    std::string_view params;
    std::string_view user_id;
    device::CoseAlgorithmIdentifier expected;
  } kTestCases[] = {
      {"[{type: 'public-key', alg: -35}, {type: 'public-key', alg: -7}]", "0",
       device::CoseAlgorithmIdentifier::kEs384},
      {"[{type: 'public-key', alg: -7}, {type: 'public-key', alg: -35}]", "1",
       device::CoseAlgorithmIdentifier::kEs256},
      {"[{type: 'public-key', alg: -257}, {type: 'public-key', alg: -35}, "
       "{type: 'public-key', alg: -7}]",
       "2", device::CoseAlgorithmIdentifier::kEs384},
  };

  for (const auto& test_case : kTestCases) {
    SCOPED_TRACE(test_case.params);
    SetTrustedVaultRecoverable();
    const base::DictValue result =
        CreateGpmPasskeyAndEvalResult(test_case.params, test_case.user_id);
    ASSERT_EQ(result.FindBool("ok"), true) << result.DebugString();
    EXPECT_EQ(result.FindInt("alg"), static_cast<int>(test_case.expected));
    delegate_observer()->WaitForDelegateDestruction();
  }
}

class GpmBrowserAuthenticatorP384DisabledBrowserTest
    : public GpmBrowserAuthenticatorP384BrowserTestBase {
 public:
  GpmBrowserAuthenticatorP384DisabledBrowserTest() {
    p384_feature_list_.InitWithFeatures(
        {device::kWebAuthnGpmPasskeysP384Assert},
        {device::kWebAuthnGpmPasskeysP384Create});
  }

 private:
  base::test::ScopedFeatureList p384_feature_list_;
};

// Requesting only ES384 while P-384 creation is disabled should show
// kMissingCapability.
IN_PROC_BROWSER_TEST_F(GpmBrowserAuthenticatorP384DisabledBrowserTest,
                       MakeCredentialP384RejectedWhenDisabled) {
  StorePasskeysVaultKeys();
  SetTrustedVaultRecoverable();

  CreateGpmPasskey("[{type: 'public-key', alg: -35}]");
  model_observer()->SetStepToObserve(Step::kMissingCapability);
  dialog_model()->OnGPMCreationConfirmed();
  model_observer()->WaitForStep();

  dialog_model()->CancelAuthenticatorRequest();
  const base::DictValue result = EvalWebAuthnResult();
  EXPECT_EQ(result.FindBool("ok"), false);
  EXPECT_THAT(result.FindStr("error"),
              testing::Optional(testing::HasSubstr("NotAllowedError")));
  EXPECT_EQ(GetExamplePasskeyCount(), 0u);
}

// Requesting [-35, -7] while P-384 creation is disabled should fall back to
// ES256.
IN_PROC_BROWSER_TEST_F(GpmBrowserAuthenticatorP384DisabledBrowserTest,
                       MakeCredentialP384FallbackToP256WhenDisabled) {
  StorePasskeysVaultKeys();
  SetTrustedVaultRecoverable();

  const base::DictValue result = CreateGpmPasskeyAndEvalResult(
      "[{type: 'public-key', alg: -35}, {type: 'public-key', alg: -7}]");
  ASSERT_EQ(result.FindBool("ok"), true) << result.DebugString();
  EXPECT_EQ(result.FindInt("alg"),
            static_cast<int>(device::CoseAlgorithmIdentifier::kEs256));
  const std::optional<crypto::keypair::PublicKey> pubkey =
      ParseResultPublicKey(result);
  ASSERT_TRUE(pubkey);
  EXPECT_TRUE(pubkey->IsEcP256());
}

// Asserting a pre-existing synced P-384 passkey should succeed even with P-384
// creation disabled.
IN_PROC_BROWSER_TEST_F(GpmBrowserAuthenticatorP384DisabledBrowserTest,
                       GetAssertionP384PasskeyWhenCreateDisabled) {
  StorePasskeysVaultKeys();
  AddSyncedP384Passkey();

  const base::DictValue result = GetGpmAssertionAndEvalResult();
  ASSERT_EQ(result.FindBool("ok"), true) << result.DebugString();
  EXPECT_TRUE(VerifyAssertionSignature(
      result, crypto::test::FixedEcP384PublicKeyForTesting(),
      crypto::sign::ECDSA_SHA384));
}

class GpmBrowserAuthenticatorP384AssertDisabledBrowserTest
    : public GpmBrowserAuthenticatorP384BrowserTestBase {
 public:
  GpmBrowserAuthenticatorP384AssertDisabledBrowserTest() {
    p384_feature_list_.InitWithFeatures(
        {device::kWebAuthnGpmPasskeysP384Create},
        {device::kWebAuthnGpmPasskeysP384Assert});
  }

 private:
  base::test::ScopedFeatureList p384_feature_list_;
};

// Requesting only ES384 while P-384 assertion is disabled should show
// kMissingCapability even if P-384 creation is enabled.
IN_PROC_BROWSER_TEST_F(GpmBrowserAuthenticatorP384AssertDisabledBrowserTest,
                       MakeCredentialP384RejectedWhenAssertDisabled) {
  StorePasskeysVaultKeys();
  SetTrustedVaultRecoverable();

  CreateGpmPasskey("[{type: 'public-key', alg: -35}]");
  model_observer()->SetStepToObserve(Step::kMissingCapability);
  dialog_model()->OnGPMCreationConfirmed();
  model_observer()->WaitForStep();

  dialog_model()->CancelAuthenticatorRequest();
  const base::DictValue result = EvalWebAuthnResult();
  EXPECT_EQ(result.FindBool("ok"), false);
  EXPECT_THAT(result.FindStr("error"),
              testing::Optional(testing::HasSubstr("NotAllowedError")));
  EXPECT_EQ(GetExamplePasskeyCount(), 0u);
}

// Asserting a pre-existing synced P-384 passkey while P-384 assertion is
// disabled should show kGPMError.
IN_PROC_BROWSER_TEST_F(GpmBrowserAuthenticatorP384AssertDisabledBrowserTest,
                       GetAssertionP384PasskeyFailsWhenAssertDisabled) {
  StorePasskeysVaultKeys();
  AddSyncedP384Passkey();

  StartGpmAssertion();
  model_observer()->SetStepToObserve(Step::kGPMError);
  dialog_model()->OnUserConfirmedPriorityMechanism();
  model_observer()->WaitForStep();

  dialog_model()->CancelAuthenticatorRequest();
  const base::DictValue result = EvalWebAuthnResult();
  EXPECT_EQ(result.FindBool("ok"), false);
  EXPECT_THAT(result.FindStr("error"),
              testing::Optional(testing::HasSubstr("NotAllowedError")));
}

}  // namespace

#endif  // !defined(MEMORY_SANITIZER)
