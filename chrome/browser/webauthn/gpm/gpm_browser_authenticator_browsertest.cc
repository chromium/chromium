// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/webauthn/gpm/gpm_browser_authenticator.h"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "base/base64.h"
#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/strings/string_util.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "chrome/browser/trusted_vault/trusted_vault_service_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/webauthn/authenticator_request_dialog_model.h"
#include "chrome/browser/webauthn/chrome_authenticator_request_delegate.h"
#include "chrome/browser/webauthn/enclave_authenticator_browsertest_base.h"
#include "chrome/browser/webauthn/gpm/gpm_browser_authenticator_controller.h"
#include "chrome/browser/webauthn/gpm/local_user_verification.h"
#include "chrome/browser/webauthn/gpm_enclave_controller.h"
#include "chrome/browser/webauthn/test_util.h"
#include "chrome/test/base/ui_test_utils.h"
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

 protected:
  webauthn::ScopedLocalUserVerificationOverride local_uv_override_{
      /*supported=*/true};

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  std::unique_ptr<DelegateObserver> delegate_observer_;
  std::unique_ptr<ModelObserver> model_observer_;
  std::vector<Step> observed_steps_;
  raw_ptr<ChromeAuthenticatorRequestDelegate> request_delegate_;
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
  base::test::TestFuture<bool> setup_future;
  enclave_manager().SetupWithPIN("123456", setup_future.GetCallback());
  ASSERT_TRUE(setup_future.Get());
  ASSERT_TRUE(enclave_manager().IsRegistered());

  StorePasskeysVaultKeys();
  SetTrustedVaultRecoverable();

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

}  // namespace

#endif  // !defined(MEMORY_SANITIZER)
