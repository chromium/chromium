// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/password_manager/remote_actor/remote_actor_credential_sharing_impl.h"

#include <array>
#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/metrics/field_trial.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/test/with_feature_override.h"
#include "base/types/expected.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/enterprise/browser_management/management_service_factory.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/password_manager/chrome_password_manager_client.h"
#include "chrome/browser/password_manager/password_manager_test_util.h"
#include "chrome/browser/password_manager/remote_actor/remote_actor_credential_sharing_service_factory.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/browser/ui/autofill/chrome_autofill_client.h"
#include "chrome/browser/ui/passwords/remote_actor_selection_dialog_controller.h"
#include "chrome/common/password_manager/remote_actor_credential_sharing.mojom.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/device_reauth/device_auth_availability_checker.h"
#include "components/device_reauth/device_authenticator.h"
#include "components/device_reauth/mock_device_auth_availability_checker.h"
#include "components/device_reauth/mock_device_authenticator.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/omnibox/browser/omnibox_pref_names.h"
#include "components/password_manager/core/browser/features/password_features.h"
#include "components/password_manager/core/browser/password_form.h"
#include "components/password_manager/core/browser/password_store/actionable_error.h"
#include "components/password_manager/core/browser/password_store/password_form_converters.h"
#include "components/password_manager/core/browser/password_store/password_store_backend_error.h"
#include "components/password_manager/core/browser/password_store/test_password_store.h"
#include "components/password_manager/core/browser/password_string.h"
#include "components/password_manager/core/browser/remote_actor/remote_actor_credential_sharing_result.h"
#include "components/password_manager/core/browser/remote_actor/remote_actor_credential_sharing_service.h"
#include "components/password_manager/core/browser/remote_actor/remote_actor_manual_authentication_result.h"
#include "components/password_manager/core/common/password_manager_pref_names.h"
#include "components/password_manager/core/common/remote_actor/remote_actor_credential_sharing_policy.h"
#include "components/password_manager/core/common/remote_actor/remote_actor_features.h"
#include "components/policy/core/common/management/scoped_management_service_override_for_testing.h"
#include "components/sync/test/mock_sync_service.h"
#include "content/public/browser/child_process_security_policy.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/security_principal.h"
#include "content/public/browser/site_instance.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_features.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/render_frame_host_test_support.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "mojo/public/cpp/system/functions.h"
#include "mojo/public/cpp/test_support/fake_message_dispatch_context.h"
#include "net/http/http_response_headers.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace password_manager {

namespace {

using testing::_;
using testing::ByMove;
using testing::Return;

constexpr int kAIModeAllowed = 0;
constexpr int kAIModeDisabled = 1;
constexpr char kResultHistogram[] =
    "PasswordManager.RemoteActorCredentialSharing.Result";
constexpr char kGeminiResultHistogram[] =
    "PasswordManager.RemoteActorCredentialSharing.Gemini.Result";
constexpr char kSearchResultHistogram[] =
    "PasswordManager.RemoteActorCredentialSharing.Search.Result";
constexpr char kManualAuthResultHistogram[] =
    "PasswordManager.RemoteActorManualAuthentication.Result";
constexpr char kManualAuthGeminiResultHistogram[] =
    "PasswordManager.RemoteActorManualAuthentication.Gemini.Result";
constexpr char kManualAuthSearchResultHistogram[] =
    "PasswordManager.RemoteActorManualAuthentication.Search.Result";
constexpr char kGeminiOrigin[] = "https://gemini.google.com";
constexpr char kSearchOrigin[] = "https://search.google.com";
constexpr char kGoogleOrigin[] = "https://www.google.com";

class MockBadMessageHelper {
 public:
  MockBadMessageHelper() = default;
  ~MockBadMessageHelper() = default;

  MOCK_METHOD(void, OnBadMessage, (const std::string& error));

 private:
  mojo::ScopedDefaultProcessErrorHandlerForTesting error_handler_{
      base::BindRepeating(&MockBadMessageHelper::OnBadMessage,
                          base::Unretained(this))};
};

class StubRemoteActorSelectionDialogController
    : public RemoteActorSelectionDialogController {
 public:
  StubRemoteActorSelectionDialogController(
      content::WebContents* web_contents,
      std::vector<std::unique_ptr<PasswordForm>> credentials,
      const std::string& credential_domain,
      OnResultCallback callback)
      : RemoteActorSelectionDialogController(web_contents,
                                             std::move(credentials),
                                             credential_domain,
                                             std::move(callback)) {}
  ~StubRemoteActorSelectionDialogController() override = default;
  void Show() override {}
};

class StubRemoteActorManualEntryDialogController
    : public RemoteActorManualEntryDialogController {
 public:
  StubRemoteActorManualEntryDialogController(
      content::WebContents* web_contents,
      const url::Origin& target_origin,
      std::optional<bool> default_save_to_gpm,
      OnResultCallback callback)
      : RemoteActorManualEntryDialogController(web_contents,
                                               target_origin,
                                               default_save_to_gpm,
                                               std::move(callback)) {}
  ~StubRemoteActorManualEntryDialogController() override = default;

  void Show() override { shown_ = true; }

  void Submit(std::u16string username,
              std::u16string password,
              bool save_to_gpm) {
    RemoteActorManualEntryDialogResult result;
    result.username = std::move(username);
    result.password = PasswordString(std::move(password));
    result.save_to_gpm = save_to_gpm;
    Complete(std::move(result));
  }

  void Cancel() {
    Complete(base::unexpected(
        RemoteActorManualEntryDialogDismissReason::kCancelled));
  }

  void FailToShow() {
    Complete(base::unexpected(
        RemoteActorManualEntryDialogDismissReason::kFailedToShow));
  }

  bool shown() const { return shown_; }

 private:
  bool shown_ = false;
};

class MockRemoteActorCredentialSharingService
    : public RemoteActorCredentialSharingService {
 public:
  MockRemoteActorCredentialSharingService() = default;
  ~MockRemoteActorCredentialSharingService() override = default;

  MOCK_METHOD(
      void,
      SharePassword,
      (const RemoteActorCredentialSharingService::ShareParameters& params,
       RemoteActorCredentialSharingService::SharePasswordCallback callback),
      (override));
};

class MockPasswordManagerClient : public ChromePasswordManagerClient {
 public:
  static MockPasswordManagerClient* Create(content::WebContents* contents) {
    auto client =
        std::make_unique<testing::NiceMock<MockPasswordManagerClient>>(
            contents);
    MockPasswordManagerClient* raw = client.get();
    contents->SetUserData(UserDataKey(), std::move(client));
    return raw;
  }

  explicit MockPasswordManagerClient(content::WebContents* web_contents)
      : ChromePasswordManagerClient(web_contents) {}

  MOCK_METHOD(std::unique_ptr<device_reauth::DeviceAuthenticator>,
              GetDeviceAuthenticator,
              (),
              (override));
  MOCK_METHOD(std::unique_ptr<device_reauth::DeviceAuthAvailabilityChecker>,
              GetDeviceAuthAvailabilityChecker,
              (),
              (override));
  MOCK_METHOD(bool,
              IsReauthBeforeFillingRequired,
              (device_reauth::DeviceAuthAvailabilityChecker*),
              (override));
  MOCK_METHOD(bool,
              IsReauthBeforeFillingRequiredLegacy,
              (device_reauth::DeviceAuthenticator*),
              (override));
};

std::unique_ptr<KeyedService> CreateMockRemoteActorCredentialSharingService(
    content::BrowserContext* context) {
  return std::make_unique<
      testing::NiceMock<MockRemoteActorCredentialSharingService>>();
}

class RemoteActorCredentialSharingImplTest
    : public ChromeRenderViewHostTestHarness {
 public:
  explicit RemoteActorCredentialSharingImplTest(
      base::test::TaskEnvironment::TimeSource time_source =
          base::test::TaskEnvironment::TimeSource::SYSTEM_TIME)
      : ChromeRenderViewHostTestHarness(time_source) {
    feature_list_.InitWithFeatures(
        /*enabled_features=*/
        {features::kRemoteActorCredentialSharing,
         features::kRemoteActorCredentialSharingAlreadyConsented,
         features::kRemoteActorCredentialSharingRequireUserActivation,
         features::kRemoteActorCredentialSharingSaveNewCredential,
         features::kRemoteActorCredentialSharingUploadNewCredential},
        /*disabled_features=*/
        {features::kRemoteActorCredentialSharingSearch});
  }
  ~RemoteActorCredentialSharingImplTest() override = default;

  TestingProfile::TestingFactories GetTestingFactories() const override {
    return IdentityTestEnvironmentProfileAdaptor::
        GetIdentityTestEnvironmentFactories();
  }

 protected:
  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();

    identity_test_env_adaptor_ =
        std::make_unique<IdentityTestEnvironmentProfileAdaptor>(profile());

    mock_sync_service_ = static_cast<syncer::MockSyncService*>(
        SyncServiceFactory::GetInstance()->SetTestingFactoryAndUse(
            profile(),
            base::BindRepeating(
                [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
                  return std::make_unique<
                      testing::NiceMock<syncer::MockSyncService>>();
                })));

    profile_store_ = CreateAndUseTestPasswordStore(profile());

    mock_sharing_service_ =
        static_cast<MockRemoteActorCredentialSharingService*>(
            RemoteActorCredentialSharingServiceFactory::GetInstance()
                ->SetTestingFactoryAndUse(
                    profile(),
                    base::BindRepeating(
                        &CreateMockRemoteActorCredentialSharingService)));

    // Default sync config: active.
    SetSyncActive(true);
    autofill::ChromeAutofillClient::CreateForWebContents(web_contents());
    CreatePasswordManagerClient();
  }

  virtual void CreatePasswordManagerClient() {
    ChromePasswordManagerClient::CreateForWebContents(web_contents());
  }

  void TearDown() override {
    last_dialog_controller_ = nullptr;
    last_manual_entry_dialog_controller_ = nullptr;
    opener_web_contents_.reset();
    if (profile_store_) {
      profile_store_->ShutdownOnUIThread();
    }
    mock_sync_service_ = nullptr;
    mock_sharing_service_ = nullptr;
    identity_test_env_adaptor_.reset();
    ChromeRenderViewHostTestHarness::TearDown();
  }

  void NavigateAndCommit(const GURL& url) {
    content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(),
                                                               url);
    if (main_rfh()) {
      main_rfh()->GetProcess()->Init();
    }
  }

  // Recreates `web_contents()` in a fresh BrowsingInstance after isolating
  // `kSearchOrigin` for `profile()`, then navigates the main frame to
  // `main_url`.
  void RecreateWebContentsWithIsolatedSearchAndNavigate(const GURL& main_url) {
    content::ChildProcessSecurityPolicy::GetInstance()
        ->AddFutureIsolatedOrigins(
            {url::Origin::Create(GURL(kSearchOrigin))},
            content::ChildProcessSecurityPolicy::IsolatedOriginSource::TEST,
            profile());
    SetContents(CreateTestWebContents());
    autofill::ChromeAutofillClient::CreateForWebContents(web_contents());
    CreatePasswordManagerClient();
    NavigateAndCommit(main_url);
    content::RenderFrameHostTester::For(main_rfh())
        ->InitializeRenderFrameIfNeeded();
  }

  content::RenderFrameHost* CreateSubframe(content::RenderFrameHost* parent,
                                           const std::string& name,
                                           const GURL& url,
                                           bool sandbox_opaque = false) {
    content::RenderFrameHost* child =
        content::RenderFrameHostTester::For(parent)->AppendChild(name);
    auto simulator =
        content::NavigationSimulator::CreateRendererInitiated(url, child);
    if (sandbox_opaque) {
      auto headers =
          base::MakeRefCounted<net::HttpResponseHeaders>("HTTP/1.1 200 OK");
      headers->SetHeader("Content-Security-Policy", "sandbox");
      simulator->SetResponseHeaders(headers);
    }
    simulator->Commit();
    content::RenderFrameHost* committed = simulator->GetFinalRenderFrameHost();
    if (committed) {
      committed->GetProcess()->Init();
      content::RenderFrameHostTester::For(committed)
          ->InitializeRenderFrameIfNeeded();
    }
    return committed;
  }

  void SignIn(const std::string& email) {
    account_info_ =
        identity_test_env_adaptor_->identity_test_env()
            ->MakePrimaryAccountAvailable(email, signin::ConsentLevel::kSignin);
  }

  void SetSyncActive(bool active) {
    ON_CALL(*mock_sync_service_, GetDisableReasons())
        .WillByDefault(Return(syncer::SyncService::DisableReasonSet()));
    ON_CALL(*mock_sync_service_, GetTransportState())
        .WillByDefault(
            Return(active ? syncer::SyncService::TransportState::ACTIVE
                          : syncer::SyncService::TransportState::DISABLED));
    ON_CALL(*mock_sync_service_, HasSyncConsent())
        .WillByDefault(Return(active));
    ON_CALL(*mock_sync_service_->GetMockUserSettings(),
            IsInitialSyncFeatureSetupComplete())
        .WillByDefault(Return(active));
    ON_CALL(*mock_sync_service_->GetMockUserSettings(), GetSelectedTypes())
        .WillByDefault(
            Return(active ? syncer::UserSelectableTypeSet(
                                {syncer::UserSelectableType::kPasswords})
                          : syncer::UserSelectableTypeSet()));
    ON_CALL(*mock_sync_service_, GetActiveDataTypes())
        .WillByDefault(Return(active ? syncer::DataTypeSet({syncer::PASSWORDS})
                                     : syncer::DataTypeSet()));
  }

  std::unique_ptr<RemoteActorSelectionDialogController> CreateTestDialog(
      content::WebContents* web_contents,
      std::vector<std::unique_ptr<PasswordForm>> credentials,
      const std::string& credential_domain,
      base::OnceCallback<void(std::optional<PasswordForm>)> callback) {
    ++dialog_shown_count_;
    last_dialog_credentials_ = std::move(credentials);
    last_dialog_callback_ = std::move(callback);

    auto controller =
        std::make_unique<StubRemoteActorSelectionDialogController>(
            web_contents, std::vector<std::unique_ptr<PasswordForm>>(),
            credential_domain,
            base::BindOnce(
                &RemoteActorCredentialSharingImplTest::OnDialogResult,
                base::Unretained(this)));
    last_dialog_controller_ = controller.get();
    if (dialog_shown_quit_closure_) {
      std::move(dialog_shown_quit_closure_).Run();
    }
    return controller;
  }

  void OnDialogResult(std::optional<PasswordForm> form) {
    last_dialog_controller_ = nullptr;
    ASSERT_TRUE(last_dialog_callback_);
    std::move(last_dialog_callback_).Run(form);
  }

  void SimulateDialogSelection(std::optional<PasswordForm> selected_form) {
    ASSERT_TRUE(last_dialog_controller_);
    if (selected_form) {
      last_dialog_controller_->OnChooseCredentials(
          *selected_form,
          password_manager::CredentialType::CREDENTIAL_TYPE_PASSWORD);
    } else {
      last_dialog_controller_->OnCloseDialog();
    }
  }

  std::unique_ptr<RemoteActorManualEntryDialogController>
  CreateTestManualEntryDialog(
      content::WebContents* web_contents,
      const url::Origin& target_origin,
      std::optional<bool> default_save_to_gpm,
      RemoteActorManualEntryDialogController::OnResultCallback callback) {
    ++manual_entry_dialog_shown_count_;
    auto controller =
        std::make_unique<StubRemoteActorManualEntryDialogController>(
            web_contents, target_origin, default_save_to_gpm,
            base::BindOnce(
                &RemoteActorCredentialSharingImplTest::OnManualEntryDialogDone,
                base::Unretained(this), std::move(callback)));
    last_manual_entry_dialog_controller_ = controller.get();
    if (manual_entry_dialog_shown_quit_closure_) {
      std::move(manual_entry_dialog_shown_quit_closure_).Run();
    }
    return controller;
  }

  void OnManualEntryDialogDone(
      RemoteActorManualEntryDialogController::OnResultCallback callback,
      RemoteActorManualEntryDialogController::DialogOutcome result) {
    last_manual_entry_dialog_controller_ = nullptr;
    std::move(callback).Run(std::move(result));
  }

  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing>
  BindForFrame(content::RenderFrameHost* rfh) {
    RemoteActorCredentialSharingImpl::CreateForCurrentDocument(
        rfh,
        base::BindRepeating(
            &RemoteActorCredentialSharingImplTest::CreateTestDialog,
            base::Unretained(this)),
        base::BindRepeating(
            &RemoteActorCredentialSharingImplTest::CreateTestManualEntryDialog,
            base::Unretained(this)));
    RemoteActorCredentialSharingImpl* impl =
        RemoteActorCredentialSharingImpl::GetForCurrentDocument(rfh);
    EXPECT_NE(impl, nullptr);

    mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote;
    if (impl) {
      impl->Bind(remote.BindNewEndpointAndPassDedicatedReceiver());
    }
    return remote;
  }

  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing>
  SetUpAndBindFlow(const GURL& origin = GURL(kGeminiOrigin),
                   bool sign_in = true) {
    if (sign_in) {
      SignIn("user@gmail.com");
    }
    NavigateAndCommit(origin);
    content::RenderFrameHostTester::For(main_rfh())
        ->InitializeRenderFrameIfNeeded();
    return BindForFrame(main_rfh());
  }

  std::pair<std::unique_ptr<content::WebContents>,
            mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing>>
  CreateBoundGeminiContents(TestingProfile* target_profile,
                            bool attach_password_manager_client) {
    std::unique_ptr<content::WebContents> contents =
        content::WebContentsTester::CreateTestWebContents(target_profile,
                                                          nullptr);
    if (attach_password_manager_client) {
      autofill::ChromeAutofillClient::CreateForWebContents(contents.get());
      ChromePasswordManagerClient::CreateForWebContents(contents.get());
    }
    content::NavigationSimulator::NavigateAndCommitFromBrowser(
        contents.get(), GURL(kGeminiOrigin));
    content::RenderFrameHost* rfh = contents->GetPrimaryMainFrame();
    rfh->GetProcess()->Init();
    content::RenderFrameHostTester::For(rfh)->InitializeRenderFrameIfNeeded();
    mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
        BindForFrame(rfh);
    content::RenderFrameHostTester::For(rfh)->SimulateUserActivation();
    return {std::move(contents), std::move(remote)};
  }

  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing>
  SetUpPopupAndBind(const GURL& opener_url,
                    ::ui::mojom::WindowOpenDisposition disposition,
                    bool has_user_gesture) {
    opener_web_contents_ = CreateTestWebContents();
    content::NavigationSimulator::NavigateAndCommitFromBrowser(
        opener_web_contents_.get(), opener_url);
    content::WebContentsTester::For(web_contents())
        ->SetOpener(opener_web_contents_.get());
    content::WebContentsTester::For(web_contents())
        ->SetOriginalWindowOpenDisposition(disposition);

    std::unique_ptr<content::NavigationSimulator> navigation =
        content::NavigationSimulator::CreateRendererInitiated(
            GURL(kGeminiOrigin), main_rfh());
    navigation->SetHasUserGesture(has_user_gesture);
    navigation->Commit();
    main_rfh()->GetProcess()->Init();
    content::RenderFrameHostTester::For(main_rfh())
        ->InitializeRenderFrameIfNeeded();
    EXPECT_FALSE(main_rfh()->HasTransientUserActivation());
    EXPECT_EQ(main_rfh()->IsLastCrossDocumentNavigationStartedByUser(),
              has_user_gesture);
    return BindForFrame(main_rfh());
  }

  void AddProfileLogin(std::u16string_view username = u"user",
                       std::u16string_view password = u"pass") {
    PasswordForm form;
    form.url = GURL("https://example.com");
    form.signon_realm = form.url.spec();
    form.username_value = std::u16string(username);
    form.password_value = PasswordString(std::u16string(password));
    form.in_store = PasswordForm::Store::kProfileStore;
    profile_store_->AddLogin(FromPasswordForm(form));
  }

  chrome::mojom::RequestAgentAuthenticationResult RequestAuthResult(
      mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing>&
          remote,
      const std::string& gaia_id = "123456789",
      const std::string& domain = "example.com",
      const std::string& task_id = "actor_id",
      bool simulate_user_activation = true,
      bool user_has_already_consented = false,
      content::RenderFrameHost* target_rfh = nullptr) {
    if (simulate_user_activation) {
      content::RenderFrameHostTester::For(target_rfh ? target_rfh : main_rfh())
          ->SimulateUserActivation();
    }
    base::test::TestFuture<chrome::mojom::RequestAgentAuthenticationResult>
        result;
    auto options = chrome::mojom::RequestAgentAuthenticationOptions::New();
    options->user_has_already_consented = user_has_already_consented;
    remote->RequestAgentAuthentication(
        gaia_id, domain, task_id, std::move(options), result.GetCallback());
    return result.Get();
  }

  bool RequestAuth(mojo::AssociatedRemote<
                       chrome::mojom::RemoteActorCredentialSharing>& remote,
                   const std::string& gaia_id = "123456789",
                   const std::string& domain = "example.com",
                   const std::string& task_id = "actor_id",
                   bool simulate_user_activation = true,
                   bool user_has_already_consented = false) {
    return RequestAuthResult(remote, gaia_id, domain, task_id,
                             simulate_user_activation,
                             user_has_already_consented) ==
           chrome::mojom::RequestAgentAuthenticationResult::kSuccess;
  }

  base::test::TestFuture<chrome::mojom::RequestAgentAuthenticationResult>
  StartAuthResultAndWaitForDialog(
      mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing>&
          remote,
      const std::string& task_id = "actor_id",
      bool simulate_user_activation = true,
      bool user_has_already_consented = false) {
    if (simulate_user_activation) {
      content::RenderFrameHostTester::For(main_rfh())->SimulateUserActivation();
    }
    base::test::TestFuture<chrome::mojom::RequestAgentAuthenticationResult>
        result;
    base::test::TestFuture<void> dialog_shown_future;
    dialog_shown_quit_closure_ = dialog_shown_future.GetCallback();
    auto options = chrome::mojom::RequestAgentAuthenticationOptions::New();
    options->user_has_already_consented = user_has_already_consented;
    remote->RequestAgentAuthentication(
        account_info_.GetGaiaId().ToString(), "example.com", task_id,
        std::move(options), result.GetCallback());
    dialog_shown_future.Get();
    return result;
  }

  base::test::TestFuture<bool> StartAuthAndWaitForDialog(
      mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing>&
          remote,
      const std::string& task_id = "actor_id",
      bool simulate_user_activation = true,
      bool user_has_already_consented = false) {
    if (simulate_user_activation) {
      content::RenderFrameHostTester::For(main_rfh())->SimulateUserActivation();
    }
    base::test::TestFuture<bool> result;
    base::test::TestFuture<void> dialog_shown_future;
    dialog_shown_quit_closure_ = dialog_shown_future.GetCallback();
    auto options = chrome::mojom::RequestAgentAuthenticationOptions::New();
    options->user_has_already_consented = user_has_already_consented;
    remote->RequestAgentAuthentication(
        account_info_.GetGaiaId().ToString(), "example.com", task_id,
        std::move(options),
        base::BindOnce(
            [](base::OnceCallback<void(bool)> cb,
               chrome::mojom::RequestAgentAuthenticationResult r) {
              std::move(cb).Run(
                  r ==
                  chrome::mojom::RequestAgentAuthenticationResult::kSuccess);
            },
            result.GetCallback()));
    dialog_shown_future.Get();
    return result;
  }

  void SimulateTransientUserActivation(
      content::RenderFrameHost* rfh = nullptr) {
    content::RenderFrameHost* target = rfh ? rfh : main_rfh();
    content::RenderFrameHostTester::For(target)->SimulateUserActivation();
    ASSERT_TRUE(target->HasTransientUserActivation());
  }

  chrome::mojom::RequestAgentAuthenticationResult RequestManualAuth(
      mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing>&
          remote,
      const std::string& gaia_id,
      const std::string& domain = "example.com",
      const std::string& task_id = "task_1",
      bool default_save_to_gpm = false,
      bool simulate_user_activation = true,
      content::RenderFrameHost* rfh = nullptr) {
    if (simulate_user_activation) {
      SimulateTransientUserActivation(rfh);
    }
    base::test::TestFuture<chrome::mojom::RequestAgentAuthenticationResult>
        result;
    remote->RequestAgentManualAuthentication(
        chrome::mojom::RequestAgentManualAuthenticationOptions::New(
            gaia_id, domain, task_id, default_save_to_gpm),
        result.GetCallback());
    return result.Get();
  }

  base::test::TestFuture<chrome::mojom::RequestAgentAuthenticationResult>
  StartManualAuthAndWaitForDialog(
      mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing>&
          remote,
      const std::string& gaia_id,
      const std::string& domain,
      const std::string& task_id,
      bool default_save_to_gpm,
      bool simulate_user_activation = true,
      content::RenderFrameHost* rfh = nullptr) {
    if (simulate_user_activation) {
      SimulateTransientUserActivation(rfh);
    }
    base::test::TestFuture<void> shown_future;
    manual_entry_dialog_shown_quit_closure_ = shown_future.GetCallback();
    base::test::TestFuture<chrome::mojom::RequestAgentAuthenticationResult>
        result;
    remote->RequestAgentManualAuthentication(
        chrome::mojom::RequestAgentManualAuthenticationOptions::New(
            gaia_id, domain, task_id, default_save_to_gpm),
        result.GetCallback());
    EXPECT_TRUE(shown_future.Wait());
    return result;
  }

  void SetVaultLocked(bool locked) {
    ON_CALL(*mock_sync_service_->GetMockUserSettings(),
            IsTrustedVaultKeyRequiredForPreferredDataTypes())
        .WillByDefault(Return(locked));
  }

  void SetPassphraseRequired(bool required) {
    ON_CALL(*mock_sync_service_->GetMockUserSettings(),
            IsPassphraseRequiredForPreferredDataTypes())
        .WillByDefault(Return(required));
  }

  void SetPasswordManagerBlocklist(std::optional<std::string_view> domain) {
    if (domain.has_value()) {
      base::ListValue blocklist;
      blocklist.Append(*domain);
      profile()->GetTestingPrefService()->SetManagedPref(
          prefs::kPasswordManagerBlocklist, base::Value(std::move(blocklist)));
    } else {
      profile()->GetTestingPrefService()->RemoveManagedPref(
          prefs::kPasswordManagerBlocklist);
    }
    task_environment()->RunUntilIdle();
  }

  void ExpectHiddenManualAuthToggleAndPassboxSuccess(
      mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing>&
          remote,
      const std::string& domain,
      bool default_save_to_gpm,
      bool submit_save_to_gpm) {
    SCOPED_TRACE(domain);
    base::test::TestFuture<chrome::mojom::RequestAgentAuthenticationResult>
        result = StartManualAuthAndWaitForDialog(
            remote, account_info_.GetGaiaId().ToString(), domain,
            "task_" + domain, default_save_to_gpm);
    ASSERT_NE(last_manual_entry_dialog_controller_, nullptr);
    EXPECT_EQ(last_manual_entry_dialog_controller_->default_save_to_gpm(),
              std::nullopt);
    EXPECT_CALL(*mock_sharing_service_, SharePassword)
        .WillOnce(base::test::RunOnceCallback<1>(true));
    last_manual_entry_dialog_controller_->Submit(u"user", u"pw",
                                                 submit_save_to_gpm);
    EXPECT_EQ(result.Get(),
              chrome::mojom::RequestAgentAuthenticationResult::kSuccess);
  }

  chrome::mojom::SaveAgentPasswordResult SavePassword(
      mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing>&
          remote,
      const std::string& gaia_id,
      const std::string& domain,
      const std::u16string& username = u"alice",
      const std::u16string& password = u"secret123",
      bool simulate_user_activation = true,
      bool save_to_passbox = false,
      bool save_to_gpm = true,
      std::optional<std::string> task_id = std::nullopt) {
    if (simulate_user_activation) {
      content::RenderFrameHostTester::For(main_rfh())->SimulateUserActivation();
    }
    base::test::TestFuture<chrome::mojom::SaveAgentPasswordResult> result;
    remote->SaveAgentPassword(
        chrome::mojom::SaveAgentPasswordOptions::New(
            gaia_id, domain, username, password, save_to_passbox, save_to_gpm,
            std::move(task_id)),
        result.GetCallback());
    return result.Get();
  }

  void AddTestLoginAndVerifyRequestAllowed(
      mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing>&
          remote,
      bool simulate_user_activation = true) {
    AddProfileLogin();
    base::test::TestFuture<bool> result =
        StartAuthAndWaitForDialog(remote, "actor_id", simulate_user_activation);
    ASSERT_EQ(last_dialog_credentials_.size(), 1u);
    EXPECT_CALL(*mock_sharing_service_, SharePassword)
        .WillOnce(base::test::RunOnceCallback<1>(true));
    SimulateDialogSelection(*last_dialog_credentials_[0]);
    EXPECT_TRUE(result.Get());
  }

  std::unique_ptr<IdentityTestEnvironmentProfileAdaptor>
      identity_test_env_adaptor_;
  raw_ptr<syncer::MockSyncService> mock_sync_service_ = nullptr;
  scoped_refptr<TestPasswordStore> profile_store_;
  raw_ptr<MockRemoteActorCredentialSharingService> mock_sharing_service_ =
      nullptr;
  std::unique_ptr<content::WebContents> opener_web_contents_;

  AccountInfo account_info_;

  // Dialog tracking.
  int dialog_shown_count_ = 0;
  std::vector<std::unique_ptr<PasswordForm>> last_dialog_credentials_;
  base::OnceCallback<void(std::optional<PasswordForm>)> last_dialog_callback_;
  base::OnceClosure dialog_shown_quit_closure_;
  raw_ptr<StubRemoteActorSelectionDialogController> last_dialog_controller_ =
      nullptr;

  // Manual entry dialog tracking.
  int manual_entry_dialog_shown_count_ = 0;
  base::OnceClosure manual_entry_dialog_shown_quit_closure_;
  raw_ptr<StubRemoteActorManualEntryDialogController>
      last_manual_entry_dialog_controller_ = nullptr;

 private:
  policy::ScopedManagementServiceOverrideForTesting
      platform_management_service_override_{
          policy::ManagementServiceFactory::GetForPlatform(),
          policy::EnterpriseManagementAuthority::NONE};
  base::test::ScopedFeatureList feature_list_;
};

// Verify that when `kRemoteActorCredentialSharing` is enabled, binding succeeds
// on allowlisted production and sandbox origins and reaches identity checks.
TEST_F(RemoteActorCredentialSharingImplTest,
       FeatureEnabledAllowlistedOriginsSucceed) {
  for (const char* origin :
       {kGeminiOrigin, "https://gemini-preprod.corp.google.com"}) {
    SCOPED_TRACE(origin);
    base::HistogramTester histograms;
    NavigateAndCommit(GURL(origin));
    content::RenderFrameHostTester::For(main_rfh())
        ->InitializeRenderFrameIfNeeded();
    mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote;
    RemoteActorCredentialSharingImpl::BindReceiver(
        remote.BindNewEndpointAndPassDedicatedReceiver(), main_rfh());
    ASSERT_NE(
        RemoteActorCredentialSharingImpl::GetForCurrentDocument(main_rfh()),
        nullptr);
    // Expected false because the user is not signed in.
    EXPECT_FALSE(RequestAuth(remote));
    histograms.ExpectUniqueSample(
        kResultHistogram,
        RemoteActorCredentialSharingResult::kUserIdentityOrSyncStateInvalid, 1);
    histograms.ExpectUniqueSample(
        kGeminiResultHistogram,
        RemoteActorCredentialSharingResult::kUserIdentityOrSyncStateInvalid, 1);
  }
}

// Verify that arguments at the exact 255-character upper bound pass
// precondition checks without reporting a Mojo bad message.
TEST_F(RemoteActorCredentialSharingImplTest, AcceptsMaxLengthArguments) {
  base::HistogramTester histograms;
  MockBadMessageHelper bad_message_helper;
  EXPECT_CALL(bad_message_helper, OnBadMessage).Times(0);
  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow(GURL(kGeminiOrigin), /*sign_in=*/false);

  // Exact upper boundary (255 characters) must pass precondition checks
  // without reporting a bad message (fails later because user is not signed
  // in).
  const std::string max_valid_arg(255, 'a');
  EXPECT_FALSE(
      RequestAuth(remote, max_valid_arg, max_valid_arg, max_valid_arg));
  histograms.ExpectUniqueSample(
      kResultHistogram,
      RemoteActorCredentialSharingResult::kUserIdentityOrSyncStateInvalid, 1);
  histograms.ExpectUniqueSample(
      kGeminiResultHistogram,
      RemoteActorCredentialSharingResult::kUserIdentityOrSyncStateInvalid, 1);
}

// Verify that 256+ characters in any argument triggers a Mojo bad message.
TEST_F(RemoteActorCredentialSharingImplTest, ArgumentLengthLimitEnforcement) {
  struct OverLimitCase {
    const char* name;
    std::string gaia_id;
    std::string domain;
    std::string task_id;
  };
  const std::string over_limit_arg(256, 'a');
  const std::vector<OverLimitCase> cases = {
      {"gaia_id", over_limit_arg, "example.com", "actor_id"},
      {"domain", "123456789", over_limit_arg, "actor_id"},
      {"task_id", "123456789", "example.com", over_limit_arg},
  };

  for (const OverLimitCase& test_case : cases) {
    SCOPED_TRACE(test_case.name);
    mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing>
        case_remote = SetUpAndBindFlow(GURL(kGeminiOrigin), /*sign_in=*/false);
    content::RenderFrameHostTester::For(main_rfh())->SimulateUserActivation();

    MockBadMessageHelper bad_message_helper;
    base::test::TestFuture<std::string> bad_message_future;
    EXPECT_CALL(bad_message_helper, OnBadMessage)
        .WillOnce([&bad_message_future](const std::string& error) {
          bad_message_future.SetValue(error);
        });

    case_remote->RequestAgentAuthentication(
        test_case.gaia_id, test_case.domain, test_case.task_id,
        chrome::mojom::RequestAgentAuthenticationOptions::New(),
        base::DoNothing());
    EXPECT_THAT(
        bad_message_future.Get(),
        testing::HasSubstr(
            "RemoteActorCredentialSharing: Argument length limit exceeded"));
  }
}

// Verify behavior with special/null characters.
TEST_F(RemoteActorCredentialSharingImplTest, RequestWithSpecialCharacters) {
  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow(GURL(kGeminiOrigin), /*sign_in=*/false);
  EXPECT_FALSE(RequestAuth(remote, std::string("gaia\0id", 7), "example.com",
                           "actor\nhack"));
}

// Verify that `BindReceiver()` ignores subframes and does not attach an impl.
TEST_F(RemoteActorCredentialSharingImplTest, BindReceiverIgnoresSubframe) {
  NavigateAndCommit(GURL(kGeminiOrigin));
  content::RenderFrameHostTester::For(main_rfh())
      ->InitializeRenderFrameIfNeeded();
  content::RenderFrameHost* subframe =
      content::NavigationSimulator::NavigateAndCommitFromDocument(
          GURL(kGeminiOrigin), content::RenderFrameHostTester::For(main_rfh())
                                   ->AppendChild("subframe"));
  ASSERT_NE(subframe, nullptr);

  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote;
  RemoteActorCredentialSharingImpl::BindReceiver(
      remote.BindNewEndpointAndPassDedicatedReceiver(), subframe);
  remote.FlushForTesting();
  EXPECT_FALSE(remote.is_connected());
  EXPECT_EQ(RemoteActorCredentialSharingImpl::GetForCurrentDocument(subframe),
            nullptr);
}

// Binding a second receiver while the first is still bound reports a bad
// message instead of crashing, and rebinding works after disconnect.
TEST_F(RemoteActorCredentialSharingImplTest,
       DuplicateBindTriggersBadMessageAndRebindAfterDisconnectSucceeds) {
  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing>
      first_remote = SetUpAndBindFlow(GURL(kGeminiOrigin), /*sign_in=*/false);

  MockBadMessageHelper bad_message_helper;
  base::test::TestFuture<std::string> bad_message_future;
  EXPECT_CALL(bad_message_helper, OnBadMessage)
      .WillOnce([&bad_message_future](const std::string& error) {
        bad_message_future.SetValue(error);
      });

  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing>
      duplicate_remote;
  {
    mojo::FakeMessageDispatchContext fake_dispatch_context;
    RemoteActorCredentialSharingImpl::BindReceiver(
        duplicate_remote.BindNewEndpointAndPassDedicatedReceiver(), main_rfh());
  }
  EXPECT_THAT(bad_message_future.Get(),
              testing::HasSubstr(
                  "RemoteActorCredentialSharing: Receiver is already bound"));
  duplicate_remote.FlushForTesting();
  EXPECT_FALSE(duplicate_remote.is_connected());

  // The original binding stays usable, and disconnecting it allows rebinding.
  SignIn("user@gmail.com");
  AddProfileLogin();
  base::test::TestFuture<bool> share_result =
      StartAuthAndWaitForDialog(first_remote, "actor_rebind");
  ASSERT_NE(last_dialog_controller_, nullptr);
  first_remote.reset();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return last_dialog_controller_ == nullptr; }));
  EXPECT_FALSE(share_result.IsReady());

  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing>
      rebound_remote;
  RemoteActorCredentialSharingImpl::BindReceiver(
      rebound_remote.BindNewEndpointAndPassDedicatedReceiver(), main_rfh());
  base::test::TestFuture<bool> rebound_result =
      StartAuthAndWaitForDialog(rebound_remote, "actor_rebind_2");
  ASSERT_NE(last_dialog_controller_, nullptr);
  SimulateDialogSelection(std::nullopt);
  EXPECT_FALSE(rebound_result.Get());
}

// Verify that calling `RequestAgentAuthentication()` from a subframe triggers a
// bad message.
TEST_F(RemoteActorCredentialSharingImplTest,
       SubframeRequestTriggersBadMessage) {
  NavigateAndCommit(GURL(kGeminiOrigin));
  content::RenderFrameHostTester::For(main_rfh())
      ->InitializeRenderFrameIfNeeded();

  content::RenderFrameHost* subframe =
      content::NavigationSimulator::NavigateAndCommitFromDocument(
          GURL(kGeminiOrigin), content::RenderFrameHostTester::For(main_rfh())
                                   ->AppendChild("subframe"));
  ASSERT_NE(subframe, nullptr);
  subframe->GetProcess()->Init();

  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      BindForFrame(subframe);

  MockBadMessageHelper bad_message_helper;
  base::test::TestFuture<std::string> bad_message_future;
  EXPECT_CALL(bad_message_helper, OnBadMessage)
      .WillOnce([&bad_message_future](const std::string& error) {
        bad_message_future.SetValue(error);
      });

  remote->RequestAgentAuthentication(
      /*gaia_id=*/"123456789",
      /*domain=*/"example.com",
      /*task_id=*/"actor_id",
      chrome::mojom::RequestAgentAuthenticationOptions::New(),
      base::DoNothing());
  EXPECT_THAT(bad_message_future.Get(),
              testing::HasSubstr(
                  "RemoteActorCredentialSharing: Request from subframe"));
}

// Verify that calling `RequestAgentAuthentication()` on a top-level main frame
// that has entered pending deletion resolves with false without killing the
// renderer.
TEST_F(
    RemoteActorCredentialSharingImplTest,
    RequestAgentAuthentication_PendingDeletionMainFrame_ReturnsFalseWithoutBadMessage) {
  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow(GURL(kGeminiOrigin), /*sign_in=*/false);
  content::RenderFrameHost* old_rfh = main_rfh();
  content::LeaveInPendingDeletionState(old_rfh);
  NavigateAndCommit(GURL("https://example.com"));
  ASSERT_FALSE(old_rfh->IsInPrimaryMainFrame());
  ASSERT_EQ(old_rfh->GetParentOrOuterDocument(), nullptr);

  MockBadMessageHelper bad_message_helper;
  EXPECT_CALL(bad_message_helper, OnBadMessage).Times(0);

  base::test::TestFuture<chrome::mojom::RequestAgentAuthenticationResult>
      result;
  remote->RequestAgentAuthentication(
      /*gaia_id=*/"123456789",
      /*domain=*/"example.com",
      /*task_id=*/"actor_id",
      chrome::mojom::RequestAgentAuthenticationOptions::New(),
      result.GetCallback());
  EXPECT_EQ(result.Get(),
            chrome::mojom::RequestAgentAuthenticationResult::kFailed);
}

// Verify that calling `RequestAgentAuthentication()` without user activation
// fails precondition validation and returns false.
TEST_F(RemoteActorCredentialSharingImplTest,
       RequestWithoutUserGestureReturnsFalse) {
  base::HistogramTester histograms;
  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow(GURL(kGeminiOrigin), /*sign_in=*/false);

  EXPECT_FALSE(RequestAuth(remote, "123456789", "example.com", "actor_id",
                           /*simulate_user_activation=*/false));
  histograms.ExpectTotalCount(kResultHistogram, 0);
}

// Verify that a popup with a same-site opener navigated with a user gesture can
// make a single `RequestAgentAuthentication()` call without in-popup transient
// user activation, and that a subsequent call without transient activation is
// rejected.
TEST_F(RemoteActorCredentialSharingImplTest,
       PopupWithUserInitiatedNavigationAllowsOneRequestWithoutGesture) {
  base::HistogramTester histograms;
  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpPopupAndBind(GURL("https://accounts.google.com"),
                        ::ui::mojom::WindowOpenDisposition::kNewPopup,
                        /*has_user_gesture=*/true);

  // First request in the popup without transient activation passes precondition
  // validation (and returns false because not signed in).
  EXPECT_FALSE(RequestAuth(remote, "123456789", "example.com", "actor_id",
                           /*simulate_user_activation=*/false));
  histograms.ExpectUniqueSample(
      kResultHistogram,
      RemoteActorCredentialSharingResult::kUserIdentityOrSyncStateInvalid, 1);

  // Second request in the same document without transient activation fails
  // precondition validation because the one-time popup activation was consumed.
  EXPECT_FALSE(RequestAuth(remote, "123456789", "example.com", "actor_id",
                           /*simulate_user_activation=*/false));
  histograms.ExpectTotalCount(kResultHistogram, 1);
}

struct PopupRejectionTestCase {
  std::string test_name;
  std::string opener_url;
  ::ui::mojom::WindowOpenDisposition disposition;
  bool has_user_gesture = true;
};

class RemoteActorCredentialSharingPopupRejectionTest
    : public RemoteActorCredentialSharingImplTest,
      public testing::WithParamInterface<PopupRejectionTestCase> {};

TEST_P(RemoteActorCredentialSharingPopupRejectionTest,
       RejectsRequestWithoutTransientActivation) {
  const PopupRejectionTestCase& test_case = GetParam();
  base::HistogramTester histograms;
  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpPopupAndBind(GURL(test_case.opener_url), test_case.disposition,
                        test_case.has_user_gesture);

  EXPECT_FALSE(RequestAuth(remote, "123456789", "example.com", "actor_id",
                           /*simulate_user_activation=*/false));
  histograms.ExpectTotalCount(kResultHistogram, 0);
}

INSTANTIATE_TEST_SUITE_P(
    ,
    RemoteActorCredentialSharingPopupRejectionTest,
    testing::Values(
        PopupRejectionTestCase{
            .test_name = "PopupWithCrossSiteOpener",
            .opener_url = "https://example.com",
            .disposition = ::ui::mojom::WindowOpenDisposition::kNewPopup},
        PopupRejectionTestCase{
            .test_name = "NonPopupWithSameSiteOpener",
            .opener_url = "https://accounts.google.com",
            .disposition =
                ::ui::mojom::WindowOpenDisposition::kNewForegroundTab},
        PopupRejectionTestCase{
            .test_name = "PopupWithoutUserInitiatedNavigation",
            .opener_url = "https://accounts.google.com",
            .disposition = ::ui::mojom::WindowOpenDisposition::kNewPopup,
            .has_user_gesture = false}),
    [](const testing::TestParamInfo<PopupRejectionTestCase>& info) {
      return info.param.test_name;
    });

TEST_F(RemoteActorCredentialSharingImplTest,
       RejectDuplicateRequestWhenRequestAlreadyInProgress) {
  base::HistogramTester histograms;
  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow();
  AddProfileLogin();

  base::test::TestFuture<bool> first_result = StartAuthAndWaitForDialog(remote);

  // A second request while the first request is active (dialog shown) should be
  // immediately rejected with false and log `kRequestAlreadyInProgress`.
  EXPECT_FALSE(RequestAuth(remote, account_info_.GetGaiaId().ToString(),
                           "example.com", "actor_id_2"));
  histograms.ExpectBucketCount(
      kResultHistogram,
      RemoteActorCredentialSharingResult::kRequestAlreadyInProgress, 1);
  histograms.ExpectBucketCount(
      kGeminiResultHistogram,
      RemoteActorCredentialSharingResult::kRequestAlreadyInProgress, 1);

  // The first request should still proceed unaffected.
  EXPECT_CALL(*mock_sharing_service_, SharePassword)
      .WillOnce(base::test::RunOnceCallback<1>(true));
  SimulateDialogSelection(*last_dialog_credentials_[0]);
  EXPECT_TRUE(first_result.Get());

  histograms.ExpectBucketCount(kResultHistogram,
                               RemoteActorCredentialSharingResult::kSuccess, 1);
  histograms.ExpectBucketCount(kGeminiResultHistogram,
                               RemoteActorCredentialSharingResult::kSuccess, 1);
}

TEST_F(RemoteActorCredentialSharingImplTest,
       DialogCancellationLogsResultAndAllowsSubsequentRequest) {
  base::HistogramTester histograms;
  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow();
  AddProfileLogin();

  using ShareParams = RemoteActorCredentialSharingService::ShareParameters;
  EXPECT_CALL(
      *mock_sharing_service_,
      SharePassword(testing::Field(&ShareParams::task_id, "actor_id_2"), _))
      .WillOnce(base::test::RunOnceCallback<1>(true));

  // First request is cancelled by the user in the dialog.
  base::test::TestFuture<bool> first_result = StartAuthAndWaitForDialog(remote);
  SimulateDialogSelection(std::nullopt);
  EXPECT_FALSE(first_result.Get());

  // After completion, a subsequent request in the same document must succeed.
  base::test::TestFuture<bool> second_result =
      StartAuthAndWaitForDialog(remote, "actor_id_2");
  SimulateDialogSelection(*last_dialog_credentials_[0]);
  EXPECT_TRUE(second_result.Get());

  EXPECT_THAT(
      histograms.GetAllSamples(kResultHistogram),
      base::BucketsAre(
          base::Bucket(RemoteActorCredentialSharingResult::kUserCancelledDialog,
                       1),
          base::Bucket(RemoteActorCredentialSharingResult::kSuccess, 1)));
  EXPECT_THAT(
      histograms.GetAllSamples(kGeminiResultHistogram),
      base::BucketsAre(
          base::Bucket(RemoteActorCredentialSharingResult::kUserCancelledDialog,
                       1),
          base::Bucket(RemoteActorCredentialSharingResult::kSuccess, 1)));
}

TEST_F(RemoteActorCredentialSharingImplTest,
       OffTheRecordProfile_RequestRejected) {
  base::HistogramTester histograms;
  SignIn("user@gmail.com");
  TestingProfile* otr_profile =
      TestingProfile::Builder().BuildIncognito(profile());
  auto [otr_contents, remote] = CreateBoundGeminiContents(
      otr_profile, /*attach_password_manager_client=*/true);

  base::test::TestFuture<chrome::mojom::RequestAgentAuthenticationResult>
      result;
  remote->RequestAgentAuthentication(
      account_info_.GetGaiaId().ToString(), "example.com", "actor_id",
      chrome::mojom::RequestAgentAuthenticationOptions::New(),
      result.GetCallback());
  EXPECT_EQ(result.Get(),
            chrome::mojom::RequestAgentAuthenticationResult::kFailed);
  histograms.ExpectUniqueSample(
      kResultHistogram,
      RemoteActorCredentialSharingResult::kUserIdentityOrSyncStateInvalid, 1);
  histograms.ExpectUniqueSample(
      kGeminiResultHistogram,
      RemoteActorCredentialSharingResult::kUserIdentityOrSyncStateInvalid, 1);
}

TEST_F(RemoteActorCredentialSharingImplTest,
       MissingPasswordManagerClient_RequestRejected) {
  base::HistogramTester histograms;
  SignIn("user@gmail.com");
  auto [contents, remote] = CreateBoundGeminiContents(
      profile(), /*attach_password_manager_client=*/false);
  ASSERT_FALSE(ChromePasswordManagerClient::FromWebContents(contents.get()));

  base::test::TestFuture<chrome::mojom::RequestAgentAuthenticationResult>
      result;
  remote->RequestAgentAuthentication(
      account_info_.GetGaiaId().ToString(), "example.com", "actor_id",
      chrome::mojom::RequestAgentAuthenticationOptions::New(),
      result.GetCallback());
  EXPECT_EQ(result.Get(),
            chrome::mojom::RequestAgentAuthenticationResult::kFailed);
  histograms.ExpectUniqueSample(
      kResultHistogram, RemoteActorCredentialSharingResult::kOtherError, 1);
  histograms.ExpectUniqueSample(kGeminiResultHistogram,
                                RemoteActorCredentialSharingResult::kOtherError,
                                1);
}

TEST_F(RemoteActorCredentialSharingImplTest,
       WebContentsDestroyedWhileRequestInProgress) {
  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow();
  AddProfileLogin();

  base::test::TestFuture<void> disconnect_future;
  remote.set_disconnect_handler(disconnect_future.GetCallback());

  base::test::TestFuture<bool> result_future =
      StartAuthAndWaitForDialog(remote);

  // Destroy the `WebContents` (and therefore the `RenderFrameHost` and
  // `DocumentUserData`) while the authentication request dialog is in flight.
  DeleteContents();

  // The remote should observe a disconnection on the pipe, and the callback
  // should not be run when the tab is closed.
  EXPECT_TRUE(disconnect_future.Wait());
  EXPECT_FALSE(result_future.IsReady());
}

struct PolicyMatrixTestCase {
  std::string test_name;
  std::string origin;
  bool enable_search_feature = false;
  bool is_managed_profile = false;
  std::optional<glic::prefs::GlicSparkPolicyState> spark_policy;
  std::optional<int> aim_policy;
  bool expected_allowed = false;
  std::string actor_histogram;
};

class RemoteActorCredentialSharingPolicyMatrixTest
    : public RemoteActorCredentialSharingImplTest,
      public testing::WithParamInterface<PolicyMatrixTestCase> {};

TEST_P(RemoteActorCredentialSharingPolicyMatrixTest, EnforcesEnterprisePolicy) {
  const PolicyMatrixTestCase& test_case = GetParam();
  base::test::ScopedFeatureList search_feature_list;
  if (test_case.enable_search_feature) {
    search_feature_list.InitAndEnableFeature(
        features::kRemoteActorCredentialSharingSearch);
  }

  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow(GURL(test_case.origin));

  std::optional<policy::ScopedManagementServiceOverrideForTesting>
      profile_management_override;
  if (test_case.is_managed_profile) {
    profile_management_override.emplace(
        policy::ManagementServiceFactory::GetForProfile(profile()),
        policy::EnterpriseManagementAuthority::CLOUD);
  }
  if (test_case.spark_policy.has_value()) {
    profile()->GetTestingPrefService()->SetManagedPref(
        glic::prefs::kGlicSparkPolicySettings,
        base::Value(std::to_underlying(*test_case.spark_policy)));
  }
  if (test_case.aim_policy.has_value()) {
    profile()->GetTestingPrefService()->SetManagedPref(
        omnibox::kAIModeSettings, base::Value(*test_case.aim_policy));
  }

  base::HistogramTester histograms;
  if (test_case.expected_allowed) {
    AddTestLoginAndVerifyRequestAllowed(remote);
    histograms.ExpectUniqueSample(
        kResultHistogram, RemoteActorCredentialSharingResult::kSuccess, 1);
    histograms.ExpectUniqueSample(test_case.actor_histogram,
                                  RemoteActorCredentialSharingResult::kSuccess,
                                  1);
    return;
  }

  EXPECT_FALSE(RequestAuth(remote, account_info_.GetGaiaId().ToString()));
  histograms.ExpectUniqueSample(
      kResultHistogram, RemoteActorCredentialSharingResult::kBlockedByPolicy,
      1);
  histograms.ExpectUniqueSample(
      test_case.actor_histogram,
      RemoteActorCredentialSharingResult::kBlockedByPolicy, 1);
}

INSTANTIATE_TEST_SUITE_P(
    ,
    RemoteActorCredentialSharingPolicyMatrixTest,
    testing::Values(
        PolicyMatrixTestCase{
            .test_name = "GeminiPolicyDisabled_Rejected",
            .origin = kGeminiOrigin,
            .spark_policy = glic::prefs::GlicSparkPolicyState::kDisabled,
            .actor_histogram = kGeminiResultHistogram},
        PolicyMatrixTestCase{
            .test_name = "GeminiPolicyEnabled_Allowed",
            .origin = kGeminiOrigin,
            .spark_policy = glic::prefs::GlicSparkPolicyState::kEnabled,
            .expected_allowed = true,
            .actor_histogram = kGeminiResultHistogram},
        PolicyMatrixTestCase{
            .test_name = "GeminiUnmanagedProfile_AllowedByDefault",
            .origin = kGeminiOrigin,
            .expected_allowed = true,
            .actor_histogram = kGeminiResultHistogram},
        PolicyMatrixTestCase{
            .test_name = "GeminiManagedProfileWithoutPolicy_Rejected",
            .origin = kGeminiOrigin,
            .is_managed_profile = true,
            .actor_histogram = kGeminiResultHistogram},
        PolicyMatrixTestCase{
            .test_name = "GeminiPolicyDisabledWithAimAllowed_Rejected",
            .origin = kGeminiOrigin,
            .spark_policy = glic::prefs::GlicSparkPolicyState::kDisabled,
            .aim_policy = kAIModeAllowed,
            .actor_histogram = kGeminiResultHistogram},
        PolicyMatrixTestCase{
            .test_name = "GeminiPolicyEnabledWithAimDisabled_Allowed",
            .origin = kGeminiOrigin,
            .spark_policy = glic::prefs::GlicSparkPolicyState::kEnabled,
            .aim_policy = kAIModeDisabled,
            .expected_allowed = true,
            .actor_histogram = kGeminiResultHistogram},
        PolicyMatrixTestCase{
            .test_name = "SearchPolicyDisabledWithSparkEnabled_Rejected",
            .origin = kSearchOrigin,
            .enable_search_feature = true,
            .spark_policy = glic::prefs::GlicSparkPolicyState::kEnabled,
            .aim_policy = kAIModeDisabled,
            .actor_histogram = kSearchResultHistogram},
        PolicyMatrixTestCase{
            .test_name =
                "SearchManagedProfileWithSparkDisabled_AllowedWhenAimAllowed",
            .origin = kSearchOrigin,
            .enable_search_feature = true,
            .is_managed_profile = true,
            .spark_policy = glic::prefs::GlicSparkPolicyState::kDisabled,
            .expected_allowed = true,
            .actor_histogram = kSearchResultHistogram}),
    [](const testing::TestParamInfo<PolicyMatrixTestCase>& info) {
      return info.param.test_name;
    });

struct ActorBrandingTestCase {
  std::string test_name;
  std::string origin;
  bool enable_search_feature = false;
  std::string search_config_json;
  RemoteActorType expected_actor_type;
  std::u16string expected_title;
  std::u16string expected_subtitle;
  std::string expected_learn_more_url;
  std::string expected_icon_url;
  std::string expected_oauth_client_id;
  int expected_task_namespace_id;
  std::string expected_actor_histogram;
  std::string unexpected_actor_histogram;
};

class RemoteActorCredentialSharingActorBrandingTest
    : public RemoteActorCredentialSharingImplTest,
      public testing::WithParamInterface<ActorBrandingTestCase> {};

TEST_P(RemoteActorCredentialSharingActorBrandingTest,
       PlumbsActorBrandingAndAgentParameters) {
  const ActorBrandingTestCase& test_case = GetParam();
  base::test::ScopedFeatureList search_feature_list;
  if (test_case.enable_search_feature) {
    if (test_case.search_config_json.empty()) {
      search_feature_list.InitAndEnableFeature(
          features::kRemoteActorCredentialSharingSearch);
    } else {
      search_feature_list.InitAndEnableFeatureWithParameters(
          features::kRemoteActorCredentialSharingSearch,
          {{"search_config_json", test_case.search_config_json}});
    }
  }

  base::HistogramTester histograms;
  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow(GURL(test_case.origin));
  AddProfileLogin();

  base::test::TestFuture<bool> result =
      StartAuthAndWaitForDialog(remote, "actor_task_id");

  ASSERT_NE(last_dialog_controller_, nullptr);
  EXPECT_EQ(last_dialog_controller_->GetActorType(),
            test_case.expected_actor_type);
  EXPECT_EQ(last_dialog_controller_->GetTitle(), test_case.expected_title);
  EXPECT_EQ(last_dialog_controller_->GetSubtitle(),
            test_case.expected_subtitle);
  EXPECT_EQ(last_dialog_controller_->GetLearnMoreUrl(),
            GURL(test_case.expected_learn_more_url));
  EXPECT_EQ(last_dialog_controller_->GetActorIconUrl(),
            GURL(test_case.expected_icon_url));

  RemoteActorCredentialSharingService::ShareParameters captured_params;
  EXPECT_CALL(*mock_sharing_service_, SharePassword)
      .WillOnce(testing::DoAll(testing::SaveArg<0>(&captured_params),
                               base::test::RunOnceCallback<1>(true)));
  SimulateDialogSelection(*last_dialog_credentials_[0]);
  EXPECT_TRUE(result.Get());

  EXPECT_EQ(captured_params.actor_oauth_client_id,
            test_case.expected_oauth_client_id);
  EXPECT_EQ(captured_params.task_namespace_id,
            test_case.expected_task_namespace_id);
  histograms.ExpectUniqueSample(
      kResultHistogram, RemoteActorCredentialSharingResult::kSuccess, 1);
  histograms.ExpectUniqueSample(test_case.expected_actor_histogram,
                                RemoteActorCredentialSharingResult::kSuccess,
                                1);
  histograms.ExpectTotalCount(test_case.unexpected_actor_histogram, 0);
}

INSTANTIATE_TEST_SUITE_P(
    ,
    RemoteActorCredentialSharingActorBrandingTest,
    testing::Values(
        ActorBrandingTestCase{
            .test_name = "GeminiDefault",
            .origin = kGeminiOrigin,
            .expected_actor_type = RemoteActorType::kGemini,
            .expected_title =
                u"Allow Gemini to sign in to example.com for you?",
            .expected_subtitle =
                u"Gemini can use Google Password Manager to sign in for you. "
                u"Learn how Gemini handles your data",
            .expected_learn_more_url =
                "https://support.google.com/gemini?p=lm_gpm_data",
            .expected_oauth_client_id =
                "320695880279-gnq6the97ga85scn208u5jctnk82qelk."
                "apps.googleusercontent.com",
            .expected_task_namespace_id = 30,
            .expected_actor_histogram = kGeminiResultHistogram,
            .unexpected_actor_histogram = kSearchResultHistogram},
        ActorBrandingTestCase{
            .test_name = "SearchDefault",
            .origin = kSearchOrigin,
            .enable_search_feature = true,
            .expected_actor_type = RemoteActorType::kSearch,
            .expected_title =
                u"Allow Search Agent to sign in to example.com for you?",
            .expected_subtitle =
                u"Search Agent can use Google Password Manager to sign in for "
                u"you. Learn how Search Agent handles your data",
            .expected_learn_more_url = "https://g.co/privacypolicy",
            .expected_oauth_client_id =
                "240392999166-p989rucds3hg2lidtif5huititvl4ln1."
                "apps.googleusercontent.com",
            .expected_task_namespace_id = 41,
            .expected_actor_histogram = kSearchResultHistogram,
            .unexpected_actor_histogram = kGeminiResultHistogram},
        ActorBrandingTestCase{
            .test_name = "SearchWithFinchJsonOverrides",
            .origin = kSearchOrigin,
            .enable_search_feature = true,
            .search_config_json = R"({
              "actor_name": "Custom Search",
              "learn_more_url": "https://example.com/help",
              "icon_url": "https://example.com/icon.png",
              "oauth_client_id": "custom-search-client-id",
              "task_namespace_id": 77
            })",
            .expected_actor_type = RemoteActorType::kSearch,
            .expected_title =
                u"Allow Custom Search to sign in to example.com for you?",
            .expected_subtitle =
                u"Custom Search can use Google Password Manager to sign in for "
                u"you. Learn how Custom Search handles your data",
            .expected_learn_more_url = "https://example.com/help",
            .expected_icon_url = "https://example.com/icon.png",
            .expected_oauth_client_id = "custom-search-client-id",
            .expected_task_namespace_id = 77,
            .expected_actor_histogram = kSearchResultHistogram,
            .unexpected_actor_histogram = kGeminiResultHistogram}),
    [](const testing::TestParamInfo<ActorBrandingTestCase>& info) {
      return info.param.test_name;
    });

struct OriginRejectionTestCase {
  std::string test_name;
  std::string origin;
  bool enable_gemini_feature = false;
  bool enable_search_feature = false;
};

class RemoteActorCredentialSharingOriginRejectionTest
    : public RemoteActorCredentialSharingImplTest,
      public testing::WithParamInterface<OriginRejectionTestCase> {};

TEST_P(RemoteActorCredentialSharingOriginRejectionTest,
       LogsOtherErrorAndReturnsFalse) {
  const OriginRejectionTestCase& test_case = GetParam();
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatureStates({
      {features::kRemoteActorCredentialSharing,
       test_case.enable_gemini_feature},
      {features::kRemoteActorCredentialSharingSearch,
       test_case.enable_search_feature},
  });

  base::HistogramTester histograms;
  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow(GURL(test_case.origin));
  EXPECT_FALSE(RequestAuth(remote, account_info_.GetGaiaId().ToString()));
  histograms.ExpectUniqueSample(
      kResultHistogram, RemoteActorCredentialSharingResult::kOtherError, 1);
  histograms.ExpectTotalCount(kGeminiResultHistogram, 0);
  histograms.ExpectTotalCount(kSearchResultHistogram, 0);
}

INSTANTIATE_TEST_SUITE_P(
    ,
    RemoteActorCredentialSharingOriginRejectionTest,
    testing::Values(
        OriginRejectionTestCase{.test_name = "DisallowedOrigin",
                                .origin = "https://example.com",
                                .enable_gemini_feature = true},
        OriginRejectionTestCase{.test_name = "SearchFeatureDisabled",
                                .origin = kSearchOrigin,
                                .enable_gemini_feature = true},
        OriginRejectionTestCase{.test_name = "GeminiFeatureDisabled",
                                .origin = kGeminiOrigin,
                                .enable_search_feature = true}),
    [](const testing::TestParamInfo<OriginRejectionTestCase>& info) {
      return info.param.test_name;
    });

TEST_F(RemoteActorCredentialSharingImplTest,
       RelaxUserActivation_AllowsRequestAndSharingWithoutUserGesture) {
  base::test::ScopedFeatureList disable_user_activation_feature_list;
  disable_user_activation_feature_list.InitAndDisableFeature(
      features::kRemoteActorCredentialSharingRequireUserActivation);
  base::HistogramTester histograms;

  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow();
  ASSERT_FALSE(main_rfh()->HasTransientUserActivation());
  AddTestLoginAndVerifyRequestAllowed(remote,
                                      /*simulate_user_activation=*/false);
  histograms.ExpectUniqueSample(
      kResultHistogram, RemoteActorCredentialSharingResult::kSuccess, 1);
  histograms.ExpectUniqueSample(
      kGeminiResultHistogram, RemoteActorCredentialSharingResult::kSuccess, 1);
}

TEST_F(RemoteActorCredentialSharingImplTest,
       RequireUserActivation_ActivatesFieldTrialOnlyOnFallback) {
  constexpr char kTrialName[] = "RequireUserActivationTestTrial";
  scoped_refptr<base::FieldTrial> trial =
      base::FieldTrialList::CreateFieldTrial(kTrialName, "Disabled");
  ASSERT_TRUE(trial);

  auto feature_list = std::make_unique<base::FeatureList>();
  feature_list->InitFromCommandLine(
      features::kRemoteActorCredentialSharing.name,
      features::kRemoteActorCredentialSharingSearch.name);
  feature_list->RegisterFieldTrialOverride(
      features::kRemoteActorCredentialSharingRequireUserActivation.name,
      base::FeatureList::OVERRIDE_DISABLE_FEATURE, trial.get());
  base::test::ScopedFeatureList trial_feature_list;
  trial_feature_list.InitWithFeatureList(std::move(feature_list));
  ASSERT_FALSE(base::FieldTrialList::IsTrialActive(kTrialName));

  base::HistogramTester histograms;
  // 1. Transient user activation satisfies preconditions without querying the
  //    feature or activating the field trial.
  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow(GURL(kGeminiOrigin), /*sign_in=*/false);
  EXPECT_FALSE(RequestAuth(remote, "123456789", "example.com", "actor_id",
                           /*simulate_user_activation=*/true));
  histograms.ExpectUniqueSample(
      kResultHistogram,
      RemoteActorCredentialSharingResult::kUserIdentityOrSyncStateInvalid, 1);
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(kTrialName));

  // 2. One-time same-site popup activation also satisfies preconditions without
  //    activating the field trial.
  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing>
      popup_remote =
          SetUpPopupAndBind(GURL("https://accounts.google.com"),
                            ::ui::mojom::WindowOpenDisposition::kNewPopup,
                            /*has_user_gesture=*/true);
  EXPECT_FALSE(RequestAuth(popup_remote, "123456789", "example.com", "actor_id",
                           /*simulate_user_activation=*/false));
  histograms.ExpectUniqueSample(
      kResultHistogram,
      RemoteActorCredentialSharingResult::kUserIdentityOrSyncStateInvalid, 2);
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(kTrialName));

  // 3. A subsequent gestureless call (after popup activation is consumed) falls
  //    back to querying the feature, activating the field trial and allowing
  //    the request through precondition validation.
  ASSERT_FALSE(main_rfh()->HasTransientUserActivation());
  EXPECT_FALSE(RequestAuth(popup_remote, "123456789", "example.com", "actor_id",
                           /*simulate_user_activation=*/false));
  histograms.ExpectUniqueSample(
      kResultHistogram,
      RemoteActorCredentialSharingResult::kUserIdentityOrSyncStateInvalid, 3);
  EXPECT_TRUE(base::FieldTrialList::IsTrialActive(kTrialName));
}

TEST_F(RemoteActorCredentialSharingImplTest,
       RelaxUserActivation_StillEnforcesEnterprisePolicyAndPreconditions) {
  base::test::ScopedFeatureList disable_user_activation_feature_list;
  disable_user_activation_feature_list.InitAndDisableFeature(
      features::kRemoteActorCredentialSharingRequireUserActivation);

  base::HistogramTester histograms;
  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow();
  AddProfileLogin();
  profile()->GetTestingPrefService()->SetManagedPref(
      glic::prefs::kGlicSparkPolicySettings,
      base::Value(
          std::to_underlying(glic::prefs::GlicSparkPolicyState::kDisabled)));
  EXPECT_CALL(*mock_sharing_service_, SharePassword).Times(0);

  // Disabled enterprise policy still blocks requests without user activation.
  EXPECT_FALSE(RequestAuth(remote, account_info_.GetGaiaId().ToString(),
                           "example.com", "actor_id",
                           /*simulate_user_activation=*/false));
  histograms.ExpectUniqueSample(
      kResultHistogram, RemoteActorCredentialSharingResult::kBlockedByPolicy,
      1);

  // Argument length limits still trigger a Mojo bad message without user
  // activation.
  MockBadMessageHelper bad_message_helper;
  base::test::TestFuture<std::string> bad_message_future;
  EXPECT_CALL(bad_message_helper, OnBadMessage)
      .WillOnce([&bad_message_future](const std::string& error) {
        bad_message_future.SetValue(error);
      });
  remote->RequestAgentAuthentication(
      std::string(256, 'a'), "example.com", "actor_id",
      chrome::mojom::RequestAgentAuthenticationOptions::New(),
      base::DoNothing());
  EXPECT_THAT(
      bad_message_future.Get(),
      testing::HasSubstr(
          "RemoteActorCredentialSharing: Argument length limit exceeded"));
}

// Defense in depth: even if a compromised renderer sets
// `options->user_has_already_consented` to true while
// `kRemoteActorCredentialSharingAlreadyConsented` is disabled, the browser must
// ignore it and show the selection dialog.
TEST_F(
    RemoteActorCredentialSharingImplTest,
    UserHasAlreadyConsented_FeatureDisabled_IgnoresMojoOptionAndShowsDialog) {
  base::test::ScopedFeatureList disable_already_consented;
  disable_already_consented.InitAndDisableFeature(
      features::kRemoteActorCredentialSharingAlreadyConsented);
  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow();
  AddProfileLogin();

  base::test::TestFuture<bool> result =
      StartAuthAndWaitForDialog(remote, "actor_id",
                                /*simulate_user_activation=*/true,
                                /*user_has_already_consented=*/true);
  EXPECT_EQ(dialog_shown_count_, 1);
  ASSERT_EQ(last_dialog_credentials_.size(), 1u);

  EXPECT_CALL(*mock_sharing_service_, SharePassword)
      .WillOnce(base::test::RunOnceCallback<1>(true));
  SimulateDialogSelection(*last_dialog_credentials_[0]);
  EXPECT_TRUE(result.Get());
}

TEST_F(RemoteActorCredentialSharingImplTest,
       UserHasAlreadyConsented_FeatureEnabled_SingleCredentialSkipsDialog) {
  base::test::ScopedFeatureList search_feature_list(
      features::kRemoteActorCredentialSharingSearch);

  SignIn("user@gmail.com");
  AddProfileLogin();
  for (const auto& [origin, actor_histogram] :
       std::initializer_list<std::pair<const char*, const char*>>{
           {kGeminiOrigin, kGeminiResultHistogram},
           {kSearchOrigin, kSearchResultHistogram}}) {
    SCOPED_TRACE(origin);
    base::HistogramTester histograms;
    dialog_shown_count_ = 0;
    mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
        SetUpAndBindFlow(GURL(origin), /*sign_in=*/false);

    EXPECT_CALL(*mock_sharing_service_, SharePassword)
        .WillOnce(base::test::RunOnceCallback<1>(true));
    EXPECT_TRUE(RequestAuth(remote, account_info_.GetGaiaId().ToString(),
                            "example.com", "actor_id",
                            /*simulate_user_activation=*/true,
                            /*user_has_already_consented=*/true));
    EXPECT_EQ(dialog_shown_count_, 0);
    histograms.ExpectUniqueSample(
        kResultHistogram, RemoteActorCredentialSharingResult::kSuccess, 1);
    histograms.ExpectUniqueSample(
        actor_histogram, RemoteActorCredentialSharingResult::kSuccess, 1);
  }
}

TEST_F(RemoteActorCredentialSharingImplTest,
       UserHasAlreadyConsented_FeatureEnabled_MultipleCredentialsShowsDialog) {
  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow();
  AddProfileLogin(u"user_one", u"pass_one");
  AddProfileLogin(u"user_two", u"pass_two");

  base::test::TestFuture<bool> result =
      StartAuthAndWaitForDialog(remote, "actor_id",
                                /*simulate_user_activation=*/true,
                                /*user_has_already_consented=*/true);
  EXPECT_EQ(dialog_shown_count_, 1);
  ASSERT_EQ(last_dialog_credentials_.size(), 2u);

  EXPECT_CALL(*mock_sharing_service_, SharePassword)
      .WillOnce(base::test::RunOnceCallback<1>(true));
  SimulateDialogSelection(*last_dialog_credentials_[0]);
  EXPECT_TRUE(result.Get());
}

TEST_F(RemoteActorCredentialSharingImplTest,
       UserHasAlreadyConsented_FeatureEnabled_StillRequiresUserActivation) {
  base::HistogramTester histograms;
  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow();
  AddProfileLogin();
  EXPECT_CALL(*mock_sharing_service_, SharePassword).Times(0);

  EXPECT_FALSE(RequestAuth(remote, account_info_.GetGaiaId().ToString(),
                           "example.com", "actor_id",
                           /*simulate_user_activation=*/false,
                           /*user_has_already_consented=*/true));
  EXPECT_EQ(dialog_shown_count_, 0);
  histograms.ExpectTotalCount(kResultHistogram, 0);
}

TEST_F(RemoteActorCredentialSharingImplTest,
       UserHasAlreadyConsented_FeatureEnabled_StillEnforcesEnterprisePolicy) {
  base::HistogramTester histograms;
  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow();
  AddProfileLogin();
  profile()->GetTestingPrefService()->SetManagedPref(
      glic::prefs::kGlicSparkPolicySettings,
      base::Value(
          std::to_underlying(glic::prefs::GlicSparkPolicyState::kDisabled)));
  EXPECT_CALL(*mock_sharing_service_, SharePassword).Times(0);

  EXPECT_FALSE(RequestAuth(remote, account_info_.GetGaiaId().ToString(),
                           "example.com", "actor_id",
                           /*simulate_user_activation=*/true,
                           /*user_has_already_consented=*/true));
  EXPECT_EQ(dialog_shown_count_, 0);
  histograms.ExpectUniqueSample(
      kResultHistogram, RemoteActorCredentialSharingResult::kBlockedByPolicy,
      1);
}

TEST_F(RemoteActorCredentialSharingImplTest,
       UserHasAlreadyConsented_FeatureEnabled_FalseOptionShowsDialog) {
  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow();
  AddProfileLogin();

  base::test::TestFuture<bool> result =
      StartAuthAndWaitForDialog(remote, "actor_id",
                                /*simulate_user_activation=*/true,
                                /*user_has_already_consented=*/false);
  EXPECT_TRUE(main_rfh()->HasTransientUserActivation());
  EXPECT_EQ(dialog_shown_count_, 1);
  ASSERT_EQ(last_dialog_credentials_.size(), 1u);

  EXPECT_CALL(*mock_sharing_service_, SharePassword)
      .WillOnce(base::test::RunOnceCallback<1>(true));
  SimulateDialogSelection(*last_dialog_credentials_[0]);
  EXPECT_TRUE(result.Get());
}

TEST_F(RemoteActorCredentialSharingImplTest,
       UserHasAlreadyConsented_RequireUserActivationDisabled_SkipsDialog) {
  base::test::ScopedFeatureList disable_user_activation;
  disable_user_activation.InitAndDisableFeature(
      features::kRemoteActorCredentialSharingRequireUserActivation);

  base::HistogramTester histograms;
  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow();
  AddProfileLogin();

  // When `RequireUserActivation` is disabled and `AlreadyConsented` is enabled
  // (and OS re-auth is off), a gestureless `{userHasAlreadyConsented: true}`
  // call skips the chooser dialog and shares directly.
  EXPECT_CALL(*mock_sharing_service_, SharePassword)
      .WillOnce(base::test::RunOnceCallback<1>(true));
  EXPECT_TRUE(RequestAuth(remote, account_info_.GetGaiaId().ToString(),
                          "example.com", "actor_id",
                          /*simulate_user_activation=*/false,
                          /*user_has_already_consented=*/true));
  EXPECT_EQ(dialog_shown_count_, 0);
  histograms.ExpectUniqueSample(
      kResultHistogram, RemoteActorCredentialSharingResult::kSuccess, 1);
}

chrome::mojom::SaveAgentPasswordOptionsPtr MakeSaveOptions(
    std::string gaia_id = "gaia_id",
    std::string domain = "example.com",
    std::u16string username = u"alice",
    std::u16string password = u"secret123",
    bool save_to_passbox = false,
    bool save_to_gpm = true,
    std::optional<std::string> task_id = std::nullopt) {
  return chrome::mojom::SaveAgentPasswordOptions::New(
      std::move(gaia_id), std::move(domain), std::move(username),
      std::move(password), save_to_passbox, save_to_gpm, std::move(task_id));
}

TEST_F(RemoteActorCredentialSharingImplTest,
       SaveAgentPassword_FeatureDisabled_TriggersBadMessage) {
  base::test::ScopedFeatureList disable_save_feature;
  disable_save_feature.InitAndDisableFeature(
      features::kRemoteActorCredentialSharingSaveNewCredential);

  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow(GURL(kGeminiOrigin), /*sign_in=*/false);

  MockBadMessageHelper bad_message_helper;
  base::test::TestFuture<std::string> bad_message_future;
  EXPECT_CALL(bad_message_helper, OnBadMessage)
      .WillOnce([&bad_message_future](const std::string& error) {
        bad_message_future.SetValue(error);
      });

  remote->SaveAgentPassword(MakeSaveOptions(), base::DoNothing());
  EXPECT_THAT(bad_message_future.Get(),
              testing::HasSubstr("Save feature disabled"));
}

TEST_F(RemoteActorCredentialSharingImplTest,
       SaveAgentPassword_SearchOrigin_TriggersBadMessage) {
  base::test::ScopedFeatureList search_feature_list(
      features::kRemoteActorCredentialSharingSearch);

  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow(GURL(kSearchOrigin), /*sign_in=*/false);

  MockBadMessageHelper bad_message_helper;
  base::test::TestFuture<std::string> bad_message_future;
  EXPECT_CALL(bad_message_helper, OnBadMessage)
      .WillOnce([&bad_message_future](const std::string& error) {
        bad_message_future.SetValue(error);
      });

  remote->SaveAgentPassword(MakeSaveOptions(), base::DoNothing());
  EXPECT_THAT(bad_message_future.Get(),
              testing::HasSubstr("Save request from non-Gemini origin"));
}

TEST_F(RemoteActorCredentialSharingImplTest,
       SaveAgentPassword_Subframe_TriggersBadMessage) {
  NavigateAndCommit(GURL(kGeminiOrigin));
  content::RenderFrameHostTester::For(main_rfh())
      ->InitializeRenderFrameIfNeeded();

  content::RenderFrameHost* subframe =
      content::NavigationSimulator::NavigateAndCommitFromDocument(
          GURL(kGeminiOrigin), content::RenderFrameHostTester::For(main_rfh())
                                   ->AppendChild("subframe"));
  ASSERT_NE(subframe, nullptr);
  subframe->GetProcess()->Init();

  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      BindForFrame(subframe);

  MockBadMessageHelper bad_message_helper;
  base::test::TestFuture<std::string> bad_message_future;
  EXPECT_CALL(bad_message_helper, OnBadMessage)
      .WillOnce([&bad_message_future](const std::string& error) {
        bad_message_future.SetValue(error);
      });

  remote->SaveAgentPassword(MakeSaveOptions(), base::DoNothing());
  EXPECT_THAT(bad_message_future.Get(),
              testing::HasSubstr("Save request from subframe"));
}

TEST_F(
    RemoteActorCredentialSharingImplTest,
    SaveAgentPassword_PendingDeletionMainFrame_ReturnsFailureWithoutBadMessage) {
  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow(GURL(kGeminiOrigin), /*sign_in=*/false);
  content::RenderFrameHost* old_rfh = main_rfh();
  content::LeaveInPendingDeletionState(old_rfh);
  NavigateAndCommit(GURL("https://example.com"));
  ASSERT_FALSE(old_rfh->IsInPrimaryMainFrame());
  ASSERT_EQ(old_rfh->GetParentOrOuterDocument(), nullptr);

  MockBadMessageHelper bad_message_helper;
  EXPECT_CALL(bad_message_helper, OnBadMessage).Times(0);

  base::test::TestFuture<chrome::mojom::SaveAgentPasswordResult> result;
  remote->SaveAgentPassword(MakeSaveOptions(), result.GetCallback());
  EXPECT_EQ(result.Get(), chrome::mojom::SaveAgentPasswordResult::kSaveFailed);
}

TEST_F(RemoteActorCredentialSharingImplTest,
       SaveAgentPassword_InvalidArguments_TriggersBadMessage) {
  struct InvalidSaveCase {
    const char* name;
    std::string gaia_id;
    std::string domain;
    std::u16string username;
    std::u16string password;
    bool save_to_passbox = false;
    bool save_to_gpm = true;
    std::optional<std::string> task_id;
  };
  const std::vector<InvalidSaveCase> cases = {
      {"empty_gaia_id", "", "example.com", u"alice", u"secret"},
      {"empty_domain", "gaia_id", "", u"alice", u"secret"},
      {"empty_password", "gaia_id", "example.com", u"alice", u""},
      {"both_targets_false", "gaia_id", "example.com", u"alice", u"secret",
       false, false, "task_1"},
      {"passbox_missing_task_id", "gaia_id", "example.com", u"alice", u"secret",
       true, false, std::nullopt},
      {"passbox_empty_task_id", "gaia_id", "example.com", u"alice", u"secret",
       true, true, ""},
      {"gaia_id_too_long", std::string(256, 'a'), "example.com", u"alice",
       u"secret"},
      {"domain_too_long", "gaia_id", std::string(256, 'a'), u"alice",
       u"secret"},
      {"username_too_long", "gaia_id", "example.com", std::u16string(1025, 'u'),
       u"secret"},
      {"password_too_long", "gaia_id", "example.com", u"alice",
       std::u16string(1025, 'p')},
      {"task_id_too_long", "gaia_id", "example.com", u"alice", u"secret", true,
       false, std::string(256, 't')},
      {"nul_in_gaia_id", std::string("gaia\0id", 7), "example.com", u"alice",
       u"secret"},
      {"nul_in_domain", "gaia_id", std::string("example\0com", 11), u"alice",
       u"secret"},
      {"nul_in_username", "gaia_id", "example.com",
       std::u16string(u"al\0ce", 5), u"secret"},
      {"nul_in_password", "gaia_id", "example.com", u"alice",
       std::u16string(u"sec\0ret", 7)},
      {"nul_in_task_id", "gaia_id", "example.com", u"alice", u"secret", true,
       false, std::string("ta\0sk", 5)},
  };

  for (const auto& test_case : cases) {
    SCOPED_TRACE(test_case.name);
    mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing>
        case_remote = SetUpAndBindFlow(GURL(kGeminiOrigin), /*sign_in=*/false);

    MockBadMessageHelper bad_message_helper;
    base::test::TestFuture<std::string> bad_message_future;
    EXPECT_CALL(bad_message_helper, OnBadMessage)
        .WillOnce([&bad_message_future](const std::string& error) {
          bad_message_future.SetValue(error);
        });

    case_remote->SaveAgentPassword(
        MakeSaveOptions(test_case.gaia_id, test_case.domain, test_case.username,
                        test_case.password, test_case.save_to_passbox,
                        test_case.save_to_gpm, test_case.task_id),
        base::DoNothing());
    EXPECT_THAT(bad_message_future.Get(),
                testing::HasSubstr("Invalid save arguments"));
  }
}

TEST_F(RemoteActorCredentialSharingImplTest,
       SaveAgentPassword_ValidBoundaryArguments_NoBadMessage) {
  MockBadMessageHelper bad_message_helper;
  EXPECT_CALL(bad_message_helper, OnBadMessage).Times(0);

  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow(GURL(kGeminiOrigin), /*sign_in=*/false);

  // Max allowed boundaries (255, 255, 1024, 1024, 255) and empty username must
  // pass IPC validation without a bad message, and transient user activation is
  // consumed by `SaveAgentPassword()`.
  {
    content::RenderFrameHostTester::For(main_rfh())->SimulateUserActivation();
    ASSERT_TRUE(main_rfh()->HasTransientUserActivation());
    base::test::TestFuture<chrome::mojom::SaveAgentPasswordResult> result;
    remote->SaveAgentPassword(
        MakeSaveOptions(std::string(255, 'g'), std::string(255, 'd'),
                        std::u16string(1024, 'u'), std::u16string(1024, 'p'),
                        /*save_to_passbox=*/true, /*save_to_gpm=*/true,
                        std::string(255, 't')),
        result.GetCallback());
    EXPECT_EQ(result.Get(),
              chrome::mojom::SaveAgentPasswordResult::kNotSignedIn);
    EXPECT_FALSE(main_rfh()->HasTransientUserActivation());
  }
  {
    // Calling without user activation also returns `kSaveFailed` without
    // triggering a bad message.
    base::test::TestFuture<chrome::mojom::SaveAgentPasswordResult> result;
    remote->SaveAgentPassword(
        MakeSaveOptions("gaia_id", "example.com", u"", u"secret123", false,
                        true, std::nullopt),
        result.GetCallback());
    EXPECT_EQ(result.Get(),
              chrome::mojom::SaveAgentPasswordResult::kSaveFailed);
  }
}

TEST_F(RemoteActorCredentialSharingImplTest,
       SaveAgentPassword_Success_SavesAndConsumesActivation) {
  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow();

  EXPECT_EQ(SavePassword(remote, account_info_.GetGaiaId().ToString(),
                         "example.com", u"alice", u"secret123",
                         /*simulate_user_activation=*/true),
            chrome::mojom::SaveAgentPasswordResult::kSuccess);
  EXPECT_FALSE(main_rfh()->HasTransientUserActivation());
  task_environment()->RunUntilIdle();

  const TestPasswordStore::PasswordMap stored_map =
      GetAllLoginsSync(profile_store_.get());
  ASSERT_TRUE(stored_map.contains("https://example.com/"));
  const std::vector<PasswordForm>& stored =
      stored_map.at("https://example.com/");
  ASSERT_EQ(stored.size(), 1u);
  EXPECT_EQ(stored[0].username_value, u"alice");
  EXPECT_EQ(stored[0].password_value, u"secret123");
  EXPECT_EQ(stored[0].type, PasswordForm::Type::kManuallyAdded);

  // Second call without a fresh user gesture must be rejected.
  EXPECT_EQ(SavePassword(remote, account_info_.GetGaiaId().ToString(),
                         "other.com", u"bob", u"secret456",
                         /*simulate_user_activation=*/false),
            chrome::mojom::SaveAgentPasswordResult::kSaveFailed);
  task_environment()->RunUntilIdle();
  EXPECT_FALSE(
      GetAllLoginsSync(profile_store_.get()).contains("https://other.com/"));
}

TEST_F(RemoteActorCredentialSharingImplTest,
       SaveAgentPassword_RelaxUserActivationAllowsGesturelessSave) {
  base::test::ScopedFeatureList disable_user_activation;
  disable_user_activation.InitAndDisableFeature(
      features::kRemoteActorCredentialSharingRequireUserActivation);
  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow();

  ASSERT_FALSE(main_rfh()->HasTransientUserActivation());
  EXPECT_EQ(SavePassword(remote, account_info_.GetGaiaId().ToString(),
                         "example.com", u"alice", u"secret123",
                         /*simulate_user_activation=*/false),
            chrome::mojom::SaveAgentPasswordResult::kSuccess);
  task_environment()->RunUntilIdle();
  ASSERT_TRUE(
      GetAllLoginsSync(profile_store_.get()).contains("https://example.com/"));
}

TEST_F(
    RemoteActorCredentialSharingImplTest,
    SaveAgentPassword_RequireUserActivation_ActivatesFieldTrialOnlyOnFallback) {
  constexpr char kTrialName[] = "RequireUserActivationSaveBrowserTestTrial";
  scoped_refptr<base::FieldTrial> trial =
      base::FieldTrialList::CreateFieldTrial(kTrialName, "Disabled");
  ASSERT_TRUE(trial);

  auto feature_list = std::make_unique<base::FeatureList>();
  feature_list->InitFromCommandLine(
      std::string(features::kRemoteActorCredentialSharing.name) + "," +
          features::kRemoteActorCredentialSharingSaveNewCredential.name,
      features::kRemoteActorCredentialSharingSearch.name);
  feature_list->RegisterFieldTrialOverride(
      features::kRemoteActorCredentialSharingRequireUserActivation.name,
      base::FeatureList::OVERRIDE_DISABLE_FEATURE, trial.get());
  base::test::ScopedFeatureList trial_feature_list;
  trial_feature_list.InitWithFeatureList(std::move(feature_list));
  ASSERT_FALSE(base::FieldTrialList::IsTrialActive(kTrialName));

  // 1. Transient user activation satisfies preconditions without activating the
  //    field trial.
  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow();
  const std::string gaia = account_info_.GetGaiaId().ToString();
  EXPECT_EQ(SavePassword(remote, gaia, "first.example", u"alice", u"secret123",
                         /*simulate_user_activation=*/true),
            chrome::mojom::SaveAgentPasswordResult::kSuccess);
  EXPECT_FALSE(main_rfh()->HasTransientUserActivation());
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(kTrialName));

  // 2. One-time same-site popup activation also satisfies preconditions without
  //    activating the field trial.
  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing>
      popup_remote =
          SetUpPopupAndBind(GURL("https://accounts.google.com"),
                            ::ui::mojom::WindowOpenDisposition::kNewPopup,
                            /*has_user_gesture=*/true);
  EXPECT_EQ(SavePassword(popup_remote, gaia, "popup.example", u"bob",
                         u"secret456", /*simulate_user_activation=*/false),
            chrome::mojom::SaveAgentPasswordResult::kSuccess);
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(kTrialName));

  // 3. A subsequent gestureless call falls back to querying the feature,
  //    activating the field trial and allowing the save to succeed.
  ASSERT_FALSE(main_rfh()->HasTransientUserActivation());
  EXPECT_EQ(SavePassword(popup_remote, gaia, "gestureless.example", u"carol",
                         u"secret789", /*simulate_user_activation=*/false),
            chrome::mojom::SaveAgentPasswordResult::kSuccess);
  EXPECT_TRUE(base::FieldTrialList::IsTrialActive(kTrialName));
}

TEST_F(RemoteActorCredentialSharingImplTest,
       SaveAgentPassword_PopupWithUserInitiatedNavigationAllowsOneSave) {
  base::HistogramTester histograms;
  SignIn("user@gmail.com");
  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpPopupAndBind(GURL("https://accounts.google.com"),
                        ::ui::mojom::WindowOpenDisposition::kNewPopup,
                        /*has_user_gesture=*/true);

  // First save in the same-site user-navigated popup succeeds without in-popup
  // transient user activation.
  EXPECT_EQ(SavePassword(remote, account_info_.GetGaiaId().ToString(),
                         "example.com", u"alice", u"secret123",
                         /*simulate_user_activation=*/false),
            chrome::mojom::SaveAgentPasswordResult::kSuccess);
  task_environment()->RunUntilIdle();
  ASSERT_TRUE(
      GetAllLoginsSync(profile_store_.get()).contains("https://example.com/"));

  // Second save without transient activation fails because the one-time popup
  // activation fallback has been consumed, and a gestureless
  // `RequestAgentAuthentication()` is also rejected.
  EXPECT_EQ(SavePassword(remote, account_info_.GetGaiaId().ToString(),
                         "other.com", u"bob", u"secret456",
                         /*simulate_user_activation=*/false),
            chrome::mojom::SaveAgentPasswordResult::kSaveFailed);
  EXPECT_FALSE(RequestAuth(remote, account_info_.GetGaiaId().ToString(),
                           "example.com", "actor_id",
                           /*simulate_user_activation=*/false));
  histograms.ExpectTotalCount(kResultHistogram, 0);
}

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
TEST_F(RemoteActorCredentialSharingImplTest,
       SaveAgentPassword_PasswordManagerBlocklistPolicyBlocksDomain) {
  // Unsigned-in profile with `PasswordManagerBlocklist` set for
  // `blocked-by-policy.example` must return `kSaveFailed` (not `kNotSignedIn`).
  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow(GURL(kGeminiOrigin), /*sign_in=*/false);
  base::ListValue blocklist;
  blocklist.Append("blocked-by-policy.example");
  profile()->GetTestingPrefService()->SetManagedPref(
      prefs::kPasswordManagerBlocklist, base::Value(std::move(blocklist)));
  task_environment()->RunUntilIdle();

  EXPECT_EQ(SavePassword(remote, "wrong_gaia", "blocked-by-policy.example"),
            chrome::mojom::SaveAgentPasswordResult::kSaveFailed);
  EXPECT_EQ(SavePassword(remote, "wrong_gaia", "sub.blocked-by-policy.example"),
            chrome::mojom::SaveAgentPasswordResult::kSaveFailed);
  EXPECT_TRUE(GetAllLoginsSync(profile_store_.get()).empty());

  // Unblocked domains still proceed to identity checks.
  EXPECT_EQ(SavePassword(remote, "wrong_gaia", "allowed.example"),
            chrome::mojom::SaveAgentPasswordResult::kNotSignedIn);

  // Signed-in GPM and Passbox-only requests are also blocked for blocklisted
  // domains without uploading to Passbox or writing to GPM.
  SignIn("user@gmail.com");
  const std::string gaia = account_info_.GetGaiaId().ToString();
  EXPECT_CALL(*mock_sharing_service_, SharePassword).Times(0);
  EXPECT_EQ(SavePassword(remote, gaia, "blocked-by-policy.example", u"alice",
                         u"secret123", /*simulate_user_activation=*/true,
                         /*save_to_passbox=*/false, /*save_to_gpm=*/true),
            chrome::mojom::SaveAgentPasswordResult::kSaveFailed);
  EXPECT_EQ(SavePassword(remote, gaia, "blocked-by-policy.example", u"alice",
                         u"secret123", /*simulate_user_activation=*/true,
                         /*save_to_passbox=*/true, /*save_to_gpm=*/false,
                         "task_blocked_pb"),
            chrome::mojom::SaveAgentPasswordResult::kSaveFailed);
  task_environment()->RunUntilIdle();
  EXPECT_TRUE(GetAllLoginsSync(profile_store_.get()).empty());
}
#endif  // BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX) ||
        // BUILDFLAG(IS_CHROMEOS)

TEST_F(RemoteActorCredentialSharingImplTest,
       SaveAgentPassword_PolicyAndSavingPrefAndOtrFailClosedWithoutOracle) {
  // 1. Disabled Gemini enterprise policy returns `kSaveFailed` even when
  // unsigned-in (must not leak identity/vault state via `kNotSignedIn`).
  {
    mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
        SetUpAndBindFlow(GURL(kGeminiOrigin), /*sign_in=*/false);
    profile()->GetTestingPrefService()->SetManagedPref(
        glic::prefs::kGlicSparkPolicySettings,
        base::Value(
            std::to_underlying(glic::prefs::GlicSparkPolicyState::kDisabled)));
    EXPECT_EQ(SavePassword(remote, "wrong_gaia", "example.com"),
              chrome::mojom::SaveAgentPasswordResult::kSaveFailed);
    profile()->GetTestingPrefService()->RemoveManagedPref(
        glic::prefs::kGlicSparkPolicySettings);
  }

  // 2. Managed `kCredentialsEnableService = false` policy does NOT act as an
  // oracle before identity checks: unsigned-in requests still return
  // `kNotSignedIn` regardless of `save_to_gpm` or `save_to_passbox`.
  {
    mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
        SetUpAndBindFlow(GURL(kGeminiOrigin), /*sign_in=*/false);
    profile()->GetTestingPrefService()->SetManagedPref(
        prefs::kCredentialsEnableService, base::Value(false));
    EXPECT_EQ(SavePassword(remote, "wrong_gaia", "example.com", u"alice",
                           u"secret123", /*simulate_user_activation=*/true,
                           /*save_to_passbox=*/false, /*save_to_gpm=*/true),
              chrome::mojom::SaveAgentPasswordResult::kNotSignedIn);
    EXPECT_EQ(
        SavePassword(remote, "wrong_gaia", "example.com", u"alice",
                     u"secret123", /*simulate_user_activation=*/true,
                     /*save_to_passbox=*/true, /*save_to_gpm=*/false, "task_1"),
        chrome::mojom::SaveAgentPasswordResult::kNotSignedIn);
    profile()->GetTestingPrefService()->RemoveManagedPref(
        prefs::kCredentialsEnableService);
  }

  // 3. Off-the-record profile returns `kSaveFailed`.
  {
    TestingProfile* otr_profile =
        TestingProfile::Builder().BuildIncognito(profile());
    std::unique_ptr<content::WebContents> otr_contents =
        content::WebContentsTester::CreateTestWebContents(otr_profile, nullptr);
    autofill::ChromeAutofillClient::CreateForWebContents(otr_contents.get());
    ChromePasswordManagerClient::CreateForWebContents(otr_contents.get());
    content::NavigationSimulator::NavigateAndCommitFromBrowser(
        otr_contents.get(), GURL(kGeminiOrigin));
    content::RenderFrameHost* otr_rfh = otr_contents->GetPrimaryMainFrame();
    otr_rfh->GetProcess()->Init();
    content::RenderFrameHostTester::For(otr_rfh)->SimulateUserActivation();
    mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
        BindForFrame(otr_rfh);
    base::test::TestFuture<chrome::mojom::SaveAgentPasswordResult> result;
    remote->SaveAgentPassword(
        MakeSaveOptions("wrong_gaia", "example.com", u"alice", u"secret123"),
        result.GetCallback());
    EXPECT_EQ(result.Get(),
              chrome::mojom::SaveAgentPasswordResult::kSaveFailed);
  }
}

TEST_F(RemoteActorCredentialSharingImplTest,
       SaveAgentPassword_GpmSavingDisabledByPolicy_BlocksGpmAllowsPassboxOnly) {
  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow();
  const std::string gaia = account_info_.GetGaiaId().ToString();
  profile()->GetTestingPrefService()->SetManagedPref(
      prefs::kCredentialsEnableService, base::Value(false));

  // 1. GPM-only returns `kSaveFailed`.
  EXPECT_EQ(SavePassword(remote, gaia, "gpm-only.example", u"alice",
                         u"secret123", /*simulate_user_activation=*/true,
                         /*save_to_passbox=*/false, /*save_to_gpm=*/true),
            chrome::mojom::SaveAgentPasswordResult::kSaveFailed);

  // 2. Combined Passbox + GPM fails closed before Passbox upload when managed
  // policy disables password saving.
  EXPECT_CALL(*mock_sharing_service_, SharePassword).Times(0);
  EXPECT_EQ(
      SavePassword(remote, gaia, "both.example", u"alice", u"secret123",
                   /*simulate_user_activation=*/true,
                   /*save_to_passbox=*/true, /*save_to_gpm=*/true, "task_both"),
      chrome::mojom::SaveAgentPasswordResult::kSaveFailed);

  // 3. Passbox-only still uploads to Passbox and returns `kSuccess`.
  EXPECT_CALL(*mock_sharing_service_, SharePassword)
      .WillOnce(base::test::RunOnceCallback<1>(true));
  EXPECT_EQ(
      SavePassword(remote, gaia, "pb-only.example", u"alice", u"secret123",
                   /*simulate_user_activation=*/true,
                   /*save_to_passbox=*/true, /*save_to_gpm=*/false, "task_pb"),
      chrome::mojom::SaveAgentPasswordResult::kSuccess);

  task_environment()->RunUntilIdle();
  EXPECT_TRUE(GetAllLoginsSync(profile_store_.get()).empty());
}

TEST_F(RemoteActorCredentialSharingImplTest,
       SaveAgentPassword_MapsControllerResultsAndAntiOracleBoundaries) {
  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow(GURL(kGeminiOrigin), /*sign_in=*/false);

  // Signed out (tested before signing in because `ClearPrimaryAccount()` is
  // unsupported on ChromeOS) -> kNotSignedIn.
  EXPECT_EQ(SavePassword(remote, "any_gaia", "signedout.example"),
            chrome::mojom::SaveAgentPasswordResult::kNotSignedIn);

  SignIn("user@gmail.com");
  const std::string gaia = account_info_.GetGaiaId().ToString();

  // First save succeeds; subsequent saves for an existing username (exact match
  // or conflicting password) collapse to `kSaveFailed` without overwriting.
  ASSERT_EQ(SavePassword(remote, gaia, "example.com", u"alice", u"secret123"),
            chrome::mojom::SaveAgentPasswordResult::kSuccess);
  task_environment()->RunUntilIdle();
  EXPECT_EQ(SavePassword(remote, gaia, "example.com", u"alice", u"secret123"),
            chrome::mojom::SaveAgentPasswordResult::kSaveFailed);
  EXPECT_EQ(SavePassword(remote, gaia, "example.com", u"alice", u"different"),
            chrome::mojom::SaveAgentPasswordResult::kSaveFailed);
  task_environment()->RunUntilIdle();
  {
    const TestPasswordStore::PasswordMap stored_map =
        GetAllLoginsSync(profile_store_.get());
    ASSERT_TRUE(stored_map.contains("https://example.com/"));
    const std::vector<PasswordForm>& stored =
        stored_map.at("https://example.com/");
    ASSERT_FALSE(stored.empty());
    EXPECT_EQ(stored[0].password_value, u"secret123");
  }

  // "Never saved" blocklist (GPM-only) -> collapsed to kSaveFailed.
  StoredCredential blocked;
  blocked.url = GURL("https://blocked.example/");
  blocked.signon_realm = "https://blocked.example/";
  blocked.blocked_by_user = true;
  profile_store_->AddLogin(std::move(blocked));
  task_environment()->RunUntilIdle();
  EXPECT_EQ(
      SavePassword(remote, gaia, "blocked.example", u"alice", u"secret123"),
      chrome::mojom::SaveAgentPasswordResult::kSaveFailed);

  // Google/Gaia domain -> collapsed to kSaveFailed.
  EXPECT_EQ(SavePassword(remote, gaia, "accounts.google.com"),
            chrome::mojom::SaveAgentPasswordResult::kSaveFailed);

  // Gaia mismatch -> collapsed to kSaveFailed.
  EXPECT_EQ(SavePassword(remote, "other_gaia", "other.example"),
            chrome::mojom::SaveAgentPasswordResult::kSaveFailed);

  // Persistent refresh-token error ("Sign-in paused") -> kNotSignedIn, taking
  // precedence over kVaultLocked.
  ON_CALL(*mock_sync_service_->GetMockUserSettings(),
          IsTrustedVaultKeyRequiredForPreferredDataTypes())
      .WillByDefault(Return(true));
  identity_test_env_adaptor_->identity_test_env()
      ->UpdatePersistentErrorOfRefreshTokenForAccount(
          account_info_.GetAccountId(),
          GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
              GoogleServiceAuthError::InvalidGaiaCredentialsReason::
                  CREDENTIALS_REJECTED_BY_SERVER));
  EXPECT_EQ(SavePassword(remote, gaia, "paused.example"),
            chrome::mojom::SaveAgentPasswordResult::kNotSignedIn);
  identity_test_env_adaptor_->identity_test_env()
      ->UpdatePersistentErrorOfRefreshTokenForAccount(
          account_info_.GetAccountId(),
          GoogleServiceAuthError::AuthErrorNone());

  // Persistent Sync auth error -> kNotSignedIn, taking precedence over
  // kVaultLocked.
  ON_CALL(*mock_sync_service_, GetAuthError())
      .WillByDefault(
          Return(GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
              GoogleServiceAuthError::InvalidGaiaCredentialsReason::
                  CREDENTIALS_REJECTED_BY_SERVER)));
  EXPECT_EQ(SavePassword(remote, gaia, "sync-auth-error.example"),
            chrome::mojom::SaveAgentPasswordResult::kNotSignedIn);
  ON_CALL(*mock_sync_service_, GetAuthError())
      .WillByDefault(Return(GoogleServiceAuthError::AuthErrorNone()));

  // Vault locked (Trusted Vault & Custom Passphrase) -> kVaultLocked.
  EXPECT_EQ(SavePassword(remote, gaia, "vault.example"),
            chrome::mojom::SaveAgentPasswordResult::kVaultLocked);
  ON_CALL(*mock_sync_service_->GetMockUserSettings(),
          IsTrustedVaultKeyRequiredForPreferredDataTypes())
      .WillByDefault(Return(false));
  ON_CALL(*mock_sync_service_->GetMockUserSettings(),
          IsPassphraseRequiredForPreferredDataTypes())
      .WillByDefault(Return(true));
  EXPECT_EQ(SavePassword(remote, gaia, "vault.example"),
            chrome::mojom::SaveAgentPasswordResult::kVaultLocked);
  ON_CALL(*mock_sync_service_->GetMockUserSettings(),
          IsPassphraseRequiredForPreferredDataTypes())
      .WillByDefault(Return(false));

  // Sync disabled -> collapsed to kSaveFailed.
  SetSyncActive(false);
  EXPECT_EQ(SavePassword(remote, gaia, "nosync.example"),
            chrome::mojom::SaveAgentPasswordResult::kSaveFailed);
}

TEST_F(RemoteActorCredentialSharingImplTest,
       SaveAgentPassword_PassboxOnlyAndCombinedPassboxPlusGpm) {
  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow();
  const std::string gaia = account_info_.GetGaiaId().ToString();

  // 1. Passbox-only forwards Gemini config parameters and writes 0 GPM rows.
  RemoteActorCredentialSharingService::ShareParameters captured_params;
  EXPECT_CALL(*mock_sharing_service_, SharePassword)
      .WillOnce(testing::DoAll(testing::SaveArg<0>(&captured_params),
                               base::test::RunOnceCallback<1>(true)));
  EXPECT_EQ(SavePassword(remote, gaia, "passbox-only.example", u"alice",
                         u"secret123", /*simulate_user_activation=*/true,
                         /*save_to_passbox=*/true, /*save_to_gpm=*/false,
                         "task_pb_only"),
            chrome::mojom::SaveAgentPasswordResult::kSuccess);
  task_environment()->RunUntilIdle();
  EXPECT_EQ(captured_params.task_id, "task_pb_only");
  EXPECT_EQ(captured_params.web_origin, "https://passbox-only.example");
  EXPECT_EQ(captured_params.task_namespace_id, 30);
  EXPECT_TRUE(GetAllLoginsSync(profile_store_.get()).empty());

  // 2. Combined Passbox + GPM where Passbox fails -> returns kSaveFailed and
  // writes 0 GPM rows.
  EXPECT_CALL(*mock_sharing_service_, SharePassword)
      .WillOnce(base::test::RunOnceCallback<1>(false));
  EXPECT_EQ(SavePassword(remote, gaia, "pb-fail.example", u"alice",
                         u"secret123", /*simulate_user_activation=*/true,
                         /*save_to_passbox=*/true, /*save_to_gpm=*/true,
                         "task_pb_fail"),
            chrome::mojom::SaveAgentPasswordResult::kSaveFailed);
  task_environment()->RunUntilIdle();
  EXPECT_TRUE(GetAllLoginsSync(profile_store_.get()).empty());

  // 3. Combined Passbox + GPM where both succeed -> returns kSuccess and saves
  // to GPM.
  EXPECT_CALL(*mock_sharing_service_, SharePassword)
      .WillOnce(base::test::RunOnceCallback<1>(true));
  ASSERT_EQ(
      SavePassword(remote, gaia, "both.example", u"alice", u"secret123",
                   /*simulate_user_activation=*/true,
                   /*save_to_passbox=*/true, /*save_to_gpm=*/true, "task_both"),
      chrome::mojom::SaveAgentPasswordResult::kSuccess);
  task_environment()->RunUntilIdle();
  ASSERT_TRUE(
      GetAllLoginsSync(profile_store_.get()).contains("https://both.example/"));

  // 4. Combined Passbox + GPM where GPM already has a matching credential or
  // "Never saved" blocklist -> fails before Passbox upload without overwriting.
  StoredCredential blocked;
  blocked.url = GURL("https://blocked-both.example/");
  blocked.signon_realm = "https://blocked-both.example/";
  blocked.blocked_by_user = true;
  profile_store_->AddLogin(std::move(blocked));
  task_environment()->RunUntilIdle();

  EXPECT_CALL(*mock_sharing_service_, SharePassword).Times(0);
  EXPECT_EQ(SavePassword(remote, gaia, "both.example", u"alice", u"different",
                         /*simulate_user_activation=*/true,
                         /*save_to_passbox=*/true, /*save_to_gpm=*/true,
                         "task_conflict"),
            chrome::mojom::SaveAgentPasswordResult::kSaveFailed);
  EXPECT_EQ(SavePassword(remote, gaia, "blocked-both.example", u"alice",
                         u"secret123", /*simulate_user_activation=*/true,
                         /*save_to_passbox=*/true, /*save_to_gpm=*/true,
                         "task_blocked"),
            chrome::mojom::SaveAgentPasswordResult::kSaveFailed);
  task_environment()->RunUntilIdle();

  {
    const TestPasswordStore::PasswordMap stored_map =
        GetAllLoginsSync(profile_store_.get());
    ASSERT_TRUE(stored_map.contains("https://both.example/"));
    const std::vector<PasswordForm>& stored =
        stored_map.at("https://both.example/");
    ASSERT_FALSE(stored.empty());
    EXPECT_EQ(stored[0].password_value, u"secret123");
  }
}

TEST_F(RemoteActorCredentialSharingImplTest,
       SaveAgentPassword_IsolatedFromActiveSharingFlowAndManualAuthSerialized) {
  base::test::ScopedFeatureList enable_manual_auth(
      features::kRemoteActorManualAuthentication);
  using Result = chrome::mojom::RequestAgentAuthenticationResult;

  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow();
  const std::string gaia = account_info_.GetGaiaId().ToString();
  AddProfileLogin();

  // 1. While `RequestAgentAuthentication` dialog is open, UI-less
  //    `SaveAgentPassword` remains isolated and succeeds, whereas
  //    `RequestAgentManualAuthentication` is rejected so modal dialogs cannot
  //    stack.
  base::test::TestFuture<bool> share_result =
      StartAuthAndWaitForDialog(remote, "actor_id");
  ASSERT_EQ(dialog_shown_count_, 1);

  EXPECT_EQ(SavePassword(remote, gaia, "newsite.example", u"bob", u"pw456"),
            chrome::mojom::SaveAgentPasswordResult::kSuccess);
  EXPECT_EQ(RequestManualAuth(remote, gaia, "example.com", "task_concurrent"),
            Result::kFailed);
  EXPECT_EQ(manual_entry_dialog_shown_count_, 0);

  EXPECT_CALL(*mock_sharing_service_, SharePassword)
      .WillOnce(base::test::RunOnceCallback<1>(true));
  ASSERT_EQ(last_dialog_credentials_.size(), 1u);
  SimulateDialogSelection(*last_dialog_credentials_[0]);
  EXPECT_TRUE(share_result.Get());

  // 2. While `RequestAgentManualAuthentication` dialog is open, both
  //    `RequestAgentAuthentication` and `SaveAgentPassword` are rejected.
  base::test::TestFuture<Result> manual_result =
      StartManualAuthAndWaitForDialog(remote, gaia, "manual.example",
                                      "task_manual",
                                      /*default_save_to_gpm=*/false);
  ASSERT_EQ(manual_entry_dialog_shown_count_, 1);

  EXPECT_FALSE(RequestAuth(remote, gaia, "example.com", "actor_id_2"));
  EXPECT_EQ(dialog_shown_count_, 1);
  EXPECT_EQ(SavePassword(remote, gaia, "newsite2.example", u"bob", u"pw456"),
            chrome::mojom::SaveAgentPasswordResult::kSaveFailed);

  EXPECT_CALL(*mock_sharing_service_, SharePassword)
      .WillOnce(base::test::RunOnceCallback<1>(true));
  last_manual_entry_dialog_controller_->Submit(u"alice", u"pw123",
                                               /*save_to_gpm=*/false);
  EXPECT_EQ(manual_result.Get(), Result::kSuccess);

  // 3. While `SaveAgentPassword` is in flight (`save_controller_` active),
  //    `RequestAgentManualAuthentication` is rejected with opaque `kFailed`
  //    (before `kAccountMismatch`) without showing a dialog.
  {
    RemoteActorCredentialSharingService::SharePasswordCallback
        held_share_callback;
    EXPECT_CALL(*mock_sharing_service_, SharePassword)
        .WillOnce([&](const auto&, auto callback) {
          held_share_callback = std::move(callback);
        });
    base::test::TestFuture<chrome::mojom::SaveAgentPasswordResult> save_result;
    SimulateTransientUserActivation();
    remote->SaveAgentPassword(
        MakeSaveOptions(gaia, "inflightsave.example", u"carol", u"pw789",
                        /*save_to_passbox=*/true, /*save_to_gpm=*/false,
                        "task_save_inflight"),
        save_result.GetCallback());
    ASSERT_TRUE(
        base::test::RunUntil([&]() { return !held_share_callback.is_null(); }));

    EXPECT_EQ(RequestManualAuth(remote, "wrong_gaia_id", "example.com",
                                "task_during_save"),
              Result::kFailed);
    EXPECT_EQ(manual_entry_dialog_shown_count_, 1);

    std::move(held_share_callback).Run(true);
    EXPECT_EQ(save_result.Get(),
              chrome::mojom::SaveAgentPasswordResult::kSuccess);
  }
}

TEST_F(RemoteActorCredentialSharingImplTest,
       SaveAgentPassword_PipelinedSecondCallWhileFirstCompletesAsync) {
  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow();
  const std::string gaia = account_info_.GetGaiaId().ToString();

  // Invoke two calls back-to-back before spinning the message loop: Call 1
  // queues an async failure (`kOtherError` for invalid origin), while Call 2
  // arrives with a fresh user gesture before Call 1's posted `OnSaveCompleted`
  // executes. Call 2 must be rejected cleanly without overwriting Call 1's
  // controller or dropping its callback.
  RemoteActorCredentialSharingImpl* impl =
      RemoteActorCredentialSharingImpl::GetForCurrentDocument(main_rfh());
  ASSERT_NE(impl, nullptr);
  base::test::TestFuture<chrome::mojom::SaveAgentPasswordResult> first_result;
  base::test::TestFuture<chrome::mojom::SaveAgentPasswordResult> second_result;
  content::RenderFrameHostTester::For(main_rfh())->SimulateUserActivation();
  impl->SaveAgentPassword(
      MakeSaveOptions(gaia, "accounts.google.com", u"alice", u"secret123"),
      first_result.GetCallback());
  content::RenderFrameHostTester::For(main_rfh())->SimulateUserActivation();
  impl->SaveAgentPassword(
      MakeSaveOptions(gaia, "example.com", u"bob", u"secret456"),
      second_result.GetCallback());

  EXPECT_EQ(first_result.Get(),
            chrome::mojom::SaveAgentPasswordResult::kSaveFailed);
  EXPECT_EQ(second_result.Get(),
            chrome::mojom::SaveAgentPasswordResult::kSaveFailed);
  task_environment()->RunUntilIdle();
  EXPECT_TRUE(GetAllLoginsSync(profile_store_.get()).empty());
}

TEST_F(RemoteActorCredentialSharingImplTest,
       ManualAuthentication_FeatureDisabled_TriggersBadMessage) {
  base::test::ScopedFeatureList disable_manual_auth;
  disable_manual_auth.InitAndDisableFeature(
      features::kRemoteActorManualAuthentication);
  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow();
  MockBadMessageHelper bad_message_helper;
  base::test::TestFuture<void> bad_message_future;
  EXPECT_CALL(bad_message_helper,
              OnBadMessage(
                  testing::HasSubstr("Manual authentication feature disabled")))
      .WillOnce([&](const std::string&) { bad_message_future.SetValue(); });

  remote->RequestAgentManualAuthentication(
      chrome::mojom::RequestAgentManualAuthenticationOptions::New(
          account_info_.GetGaiaId().ToString(), "example.com", "task_1",
          /*default_save_to_gpm=*/false),
      base::DoNothing());
  ASSERT_TRUE(bad_message_future.Wait());
}

TEST_F(RemoteActorCredentialSharingImplTest,
       ManualAuthentication_Subframe_TriggersBadMessage) {
  base::test::ScopedFeatureList enable_manual_auth(
      features::kRemoteActorManualAuthentication);
  SetUpAndBindFlow();
  content::RenderFrameHost* subframe =
      content::RenderFrameHostTester::For(main_rfh())->AppendChild("subframe");
  subframe = content::NavigationSimulator::NavigateAndCommitFromDocument(
      GURL(kGeminiOrigin), subframe);
  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing>
      subframe_remote = BindForFrame(subframe);

  MockBadMessageHelper bad_message_helper;
  base::test::TestFuture<void> bad_message_future;
  EXPECT_CALL(bad_message_helper,
              OnBadMessage(testing::HasSubstr(
                  "Manual authentication request from subframe")))
      .WillOnce([&](const std::string&) { bad_message_future.SetValue(); });
  subframe_remote->RequestAgentManualAuthentication(
      chrome::mojom::RequestAgentManualAuthenticationOptions::New(
          account_info_.GetGaiaId().ToString(), "example.com", "task_1",
          /*default_save_to_gpm=*/false),
      base::DoNothing());
  ASSERT_TRUE(bad_message_future.Wait());
}

TEST_F(RemoteActorCredentialSharingImplTest,
       ManualAuthentication_DisallowedOrigin_TriggersBadMessage) {
  base::test::ScopedFeatureList enable_manual_auth(
      features::kRemoteActorManualAuthentication);
  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow(GURL("https://evil.example"), /*sign_in=*/false);
  MockBadMessageHelper bad_message_helper;
  base::test::TestFuture<void> bad_message_future;
  EXPECT_CALL(bad_message_helper,
              OnBadMessage(testing::HasSubstr(
                  "Manual authentication request from disallowed origin")))
      .WillOnce([&](const std::string&) { bad_message_future.SetValue(); });
  remote->RequestAgentManualAuthentication(
      chrome::mojom::RequestAgentManualAuthenticationOptions::New(
          "gaia", "example.com", "task_1", /*default_save_to_gpm=*/false),
      base::DoNothing());
  ASSERT_TRUE(bad_message_future.Wait());
}

TEST_F(RemoteActorCredentialSharingImplTest,
       ManualAuthentication_InvalidArgs_TriggerBadMessage) {
  base::test::ScopedFeatureList enable_manual_auth(
      features::kRemoteActorManualAuthentication);
  struct InvalidCase {
    std::string gaia_id;
    std::string domain;
    std::string task_id;
  };
  const InvalidCase cases[] = {
      {"", "example.com", "task_1"},
      {"gaia", "", "task_1"},
      {"gaia", "example.com", ""},
      {"   ", "example.com", "task_1"},
      {"gaia", "   ", "task_1"},
      {"gaia", "example.com", "   "},
      {std::string(kMaxRemoteActorIdentifierLength + 1, 'g'), "example.com",
       "task_1"},
      {"gaia\n1", "example.com", "task_1"},
      {"gaia 1", "example.com", "task_1"},
      {"gaia", " example.com", "task_1"},
      {"gaia", "http://example.com", "task_1"},
      {"gaia", "127.0.0.1", "task_1"},
      {"gaia", "localhost", "task_1"},
      {"gaia", "user:pw@example.com", "task_1"},
      {"gaia", "example.com", "task 1"},
  };
  for (const auto& c : cases) {
    SCOPED_TRACE(c.gaia_id + "|" + c.domain + "|" + c.task_id);
    mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
        SetUpAndBindFlow(GURL(kGeminiOrigin), /*sign_in=*/false);
    MockBadMessageHelper bad_message_helper;
    base::test::TestFuture<void> bad_message_future;
    EXPECT_CALL(bad_message_helper,
                OnBadMessage(testing::HasSubstr(
                    "Invalid manual authentication arguments")))
        .WillOnce([&](const std::string&) { bad_message_future.SetValue(); });
    remote->RequestAgentManualAuthentication(
        chrome::mojom::RequestAgentManualAuthenticationOptions::New(
            c.gaia_id, c.domain, c.task_id, /*default_save_to_gpm=*/false),
        base::DoNothing());
    ASSERT_TRUE(bad_message_future.Wait());
  }
}

TEST_F(
    RemoteActorCredentialSharingImplTest,
    ManualAuthentication_AllowedSearchOrigin_ReturnsFailedWithoutBadMessage) {
  base::test::ScopedFeatureList enable_features;
  enable_features.InitWithFeatures(
      /*enabled_features=*/{features::kRemoteActorManualAuthenticationSearch,
                            features::kRemoteActorCredentialSharingSearch},
      /*disabled_features=*/{features::kRemoteActorManualAuthentication});
  MockBadMessageHelper bad_message_helper;
  EXPECT_CALL(bad_message_helper, OnBadMessage).Times(0);

  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow(GURL(kSearchOrigin), /*sign_in=*/false);
  base::test::TestFuture<chrome::mojom::RequestAgentAuthenticationResult>
      result;
  remote->RequestAgentManualAuthentication(
      chrome::mojom::RequestAgentManualAuthenticationOptions::New(
          "gaia", "example.com", "task_1", /*default_save_to_gpm=*/false),
      result.GetCallback());
  EXPECT_EQ(result.Get(),
            chrome::mojom::RequestAgentAuthenticationResult::kFailed);
}

TEST_F(RemoteActorCredentialSharingImplTest,
       ManualAuthentication_GatesGeminiAndSearchFlagsIndependently) {
  // Gemini flag alone rejects Search origin with a bad message.
  {
    base::test::ScopedFeatureList gemini_only;
    gemini_only.InitWithFeatures(
        /*enabled_features=*/{features::kRemoteActorManualAuthentication,
                              features::kRemoteActorCredentialSharingSearch},
        /*disabled_features=*/{
            features::kRemoteActorManualAuthenticationSearch});
    MockBadMessageHelper bad_message_helper;
    base::test::TestFuture<std::string> bad_message_future;
    EXPECT_CALL(bad_message_helper, OnBadMessage)
        .WillOnce([&bad_message_future](const std::string& error) {
          bad_message_future.SetValue(error);
        });

    mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
        SetUpAndBindFlow(GURL(kSearchOrigin), /*sign_in=*/false);
    remote->RequestAgentManualAuthentication(
        chrome::mojom::RequestAgentManualAuthenticationOptions::New(
            "gaia", "example.com", "task_1", /*default_save_to_gpm=*/false),
        base::DoNothing());
    EXPECT_THAT(bad_message_future.Get(),
                testing::HasSubstr("Manual authentication feature disabled"));
  }

  // Search flag alone rejects Gemini origin with a bad message.
  {
    base::test::ScopedFeatureList search_only;
    search_only.InitWithFeatures(
        /*enabled_features=*/{features::kRemoteActorManualAuthenticationSearch,
                              features::kRemoteActorCredentialSharingSearch},
        /*disabled_features=*/{features::kRemoteActorManualAuthentication});
    MockBadMessageHelper bad_message_helper;
    base::test::TestFuture<std::string> bad_message_future;
    EXPECT_CALL(bad_message_helper, OnBadMessage)
        .WillOnce([&bad_message_future](const std::string& error) {
          bad_message_future.SetValue(error);
        });

    mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
        SetUpAndBindFlow(GURL(kGeminiOrigin), /*sign_in=*/false);
    remote->RequestAgentManualAuthentication(
        chrome::mojom::RequestAgentManualAuthenticationOptions::New(
            "gaia", "example.com", "task_1", /*default_save_to_gpm=*/false),
        base::DoNothing());
    EXPECT_THAT(bad_message_future.Get(),
                testing::HasSubstr("Manual authentication feature disabled"));
  }
}

TEST_F(
    RemoteActorCredentialSharingImplTest,
    ManualAuthentication_PendingDeletionMainFrame_ReturnsFailedWithoutBadMessage) {
  base::test::ScopedFeatureList enable_manual_auth(
      features::kRemoteActorManualAuthentication);
  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow(GURL(kGeminiOrigin), /*sign_in=*/false);
  content::RenderFrameHost* old_rfh = main_rfh();
  content::LeaveInPendingDeletionState(old_rfh);
  NavigateAndCommit(GURL("https://example.com"));
  ASSERT_FALSE(old_rfh->IsInPrimaryMainFrame());
  ASSERT_EQ(old_rfh->GetParentOrOuterDocument(), nullptr);

  MockBadMessageHelper bad_message_helper;
  EXPECT_CALL(bad_message_helper, OnBadMessage).Times(0);

  base::test::TestFuture<chrome::mojom::RequestAgentAuthenticationResult>
      result;
  remote->RequestAgentManualAuthentication(
      chrome::mojom::RequestAgentManualAuthenticationOptions::New(
          "gaia", "example.com", "task_1", /*default_save_to_gpm=*/false),
      result.GetCallback());
  EXPECT_EQ(result.Get(),
            chrome::mojom::RequestAgentAuthenticationResult::kFailed);
}

class RemoteActorCredentialSharingImplReauthTest
    : public base::test::WithFeatureOverride,
      public RemoteActorCredentialSharingImplTest {
 public:
  RemoteActorCredentialSharingImplReauthTest()
      : base::test::WithFeatureOverride(features::kDeviceReauthRefactor) {}

 protected:
  void CreatePasswordManagerClient() override {
    mock_client_ = MockPasswordManagerClient::Create(web_contents());
  }

  void TearDown() override {
    mock_client_ = nullptr;
    RemoteActorCredentialSharingImplTest::TearDown();
  }

  // Configures `mock_client_` to require device reauthentication and captures
  // the authentication callback into `auth_callback`.
  void ExpectReauthPrompt(
      device_reauth::DeviceAuthenticator::AuthenticateCallback& auth_callback) {
    auto authenticator =
        std::make_unique<device_reauth::MockDeviceAuthenticator>();
    EXPECT_CALL(*authenticator, AuthenticateWithMessage(_, _))
        .WillOnce([&auth_callback](
                      const std::u16string&,
                      device_reauth::DeviceAuthenticator::AuthenticateCallback
                          callback) { auth_callback = std::move(callback); });
    if (IsParamFeatureEnabled()) {
      auto checker = std::make_unique<testing::NiceMock<
          device_reauth::MockDeviceAuthAvailabilityChecker>>();
      device_reauth::DeviceAuthAvailabilityChecker* checker_ptr = checker.get();
      EXPECT_CALL(*mock_client_, GetDeviceAuthAvailabilityChecker)
          .WillOnce(Return(ByMove(std::move(checker))));
      EXPECT_CALL(*mock_client_, IsReauthBeforeFillingRequired(checker_ptr))
          .WillOnce(Return(true));
      EXPECT_CALL(*mock_client_, IsReauthBeforeFillingRequiredLegacy).Times(0);
      EXPECT_CALL(*mock_client_, GetDeviceAuthenticator)
          .WillOnce(Return(ByMove(std::move(authenticator))));
    } else {
      auto availability_authenticator = std::make_unique<
          testing::NiceMock<device_reauth::MockDeviceAuthenticator>>();
      device_reauth::DeviceAuthenticator* availability_authenticator_ptr =
          availability_authenticator.get();
      EXPECT_CALL(*mock_client_, GetDeviceAuthAvailabilityChecker).Times(0);
      EXPECT_CALL(*mock_client_, IsReauthBeforeFillingRequired).Times(0);
      EXPECT_CALL(*mock_client_, IsReauthBeforeFillingRequiredLegacy(
                                     availability_authenticator_ptr))
          .WillOnce(Return(true));
      EXPECT_CALL(*mock_client_, GetDeviceAuthenticator)
          .WillOnce(Return(ByMove(std::move(availability_authenticator))))
          .WillOnce(Return(ByMove(std::move(authenticator))));
    }
  }

  raw_ptr<MockPasswordManagerClient> mock_client_ = nullptr;
};

TEST_P(RemoteActorCredentialSharingImplReauthTest,
       ReauthSucceeds_SharesCredential) {
  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow();
  AddProfileLogin();

  base::test::TestFuture<bool> result = StartAuthAndWaitForDialog(remote);
  ASSERT_EQ(last_dialog_credentials_.size(), 1u);

  device_reauth::DeviceAuthenticator::AuthenticateCallback auth_callback;
  ExpectReauthPrompt(auth_callback);
  EXPECT_CALL(*mock_sharing_service_, SharePassword).Times(0);

  SimulateDialogSelection(*last_dialog_credentials_[0]);
  ASSERT_TRUE(auth_callback);
  EXPECT_FALSE(result.IsReady());
  testing::Mock::VerifyAndClearExpectations(mock_sharing_service_);

  EXPECT_CALL(*mock_sharing_service_, SharePassword)
      .WillOnce(base::test::RunOnceCallback<1>(true));
  std::move(auth_callback).Run(true);
  EXPECT_TRUE(result.Get());
}

TEST_P(RemoteActorCredentialSharingImplReauthTest,
       ReauthFails_DoesNotShareCredential) {
  base::HistogramTester histograms;
  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow();
  AddProfileLogin();

  base::test::TestFuture<bool> result = StartAuthAndWaitForDialog(remote);
  ASSERT_EQ(last_dialog_credentials_.size(), 1u);

  device_reauth::DeviceAuthenticator::AuthenticateCallback auth_callback;
  ExpectReauthPrompt(auth_callback);
  EXPECT_CALL(*mock_sharing_service_, SharePassword).Times(0);

  SimulateDialogSelection(*last_dialog_credentials_[0]);
  ASSERT_TRUE(auth_callback);
  std::move(auth_callback).Run(false);

  EXPECT_FALSE(result.Get());
  histograms.ExpectUniqueSample(
      kResultHistogram,
      RemoteActorCredentialSharingResult::kAuthenticatorFailed, 1);
  histograms.ExpectUniqueSample(
      kGeminiResultHistogram,
      RemoteActorCredentialSharingResult::kAuthenticatorFailed, 1);
}

TEST_P(RemoteActorCredentialSharingImplReauthTest,
       ReauthNotRequired_SharesWithoutPrompt) {
  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow();
  AddProfileLogin();

  base::test::TestFuture<bool> result = StartAuthAndWaitForDialog(remote);
  ASSERT_EQ(last_dialog_credentials_.size(), 1u);

  if (IsParamFeatureEnabled()) {
    auto checker = std::make_unique<
        testing::NiceMock<device_reauth::MockDeviceAuthAvailabilityChecker>>();
    device_reauth::DeviceAuthAvailabilityChecker* checker_ptr = checker.get();
    EXPECT_CALL(*mock_client_, GetDeviceAuthAvailabilityChecker)
        .WillOnce(Return(ByMove(std::move(checker))));
    EXPECT_CALL(*mock_client_, IsReauthBeforeFillingRequired(checker_ptr))
        .WillOnce(Return(false));
    EXPECT_CALL(*mock_client_, IsReauthBeforeFillingRequiredLegacy).Times(0);
    EXPECT_CALL(*mock_client_, GetDeviceAuthenticator).Times(0);
  } else {
    auto availability_authenticator = std::make_unique<
        testing::NiceMock<device_reauth::MockDeviceAuthenticator>>();
    device_reauth::DeviceAuthenticator* availability_authenticator_ptr =
        availability_authenticator.get();
    EXPECT_CALL(*availability_authenticator, AuthenticateWithMessage).Times(0);
    EXPECT_CALL(*mock_client_, GetDeviceAuthAvailabilityChecker).Times(0);
    EXPECT_CALL(*mock_client_, IsReauthBeforeFillingRequired).Times(0);
    EXPECT_CALL(*mock_client_, IsReauthBeforeFillingRequiredLegacy(
                                   availability_authenticator_ptr))
        .WillOnce(Return(false));
    EXPECT_CALL(*mock_client_, GetDeviceAuthenticator)
        .WillOnce(Return(ByMove(std::move(availability_authenticator))));
  }
  EXPECT_CALL(*mock_sharing_service_, SharePassword)
      .WillOnce(base::test::RunOnceCallback<1>(true));

  SimulateDialogSelection(*last_dialog_credentials_[0]);
  EXPECT_TRUE(result.Get());
}

TEST_P(RemoteActorCredentialSharingImplReauthTest,
       NullAvailabilityProvider_SharesWithoutPrompt) {
  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow();
  AddProfileLogin();

  base::test::TestFuture<bool> result = StartAuthAndWaitForDialog(remote);
  ASSERT_EQ(last_dialog_credentials_.size(), 1u);

  if (IsParamFeatureEnabled()) {
    EXPECT_CALL(*mock_client_, GetDeviceAuthAvailabilityChecker)
        .WillOnce(Return(ByMove(nullptr)));
    EXPECT_CALL(*mock_client_, GetDeviceAuthenticator).Times(0);
  } else {
    EXPECT_CALL(*mock_client_, GetDeviceAuthAvailabilityChecker).Times(0);
    EXPECT_CALL(*mock_client_, GetDeviceAuthenticator)
        .WillOnce(Return(ByMove(nullptr)));
  }
  EXPECT_CALL(*mock_client_, IsReauthBeforeFillingRequired).Times(0);
  EXPECT_CALL(*mock_client_, IsReauthBeforeFillingRequiredLegacy).Times(0);
  EXPECT_CALL(*mock_sharing_service_, SharePassword)
      .WillOnce(base::test::RunOnceCallback<1>(true));

  SimulateDialogSelection(*last_dialog_credentials_[0]);
  EXPECT_TRUE(result.Get());
}

INSTANTIATE_FEATURE_OVERRIDE_TEST_SUITE(
    RemoteActorCredentialSharingImplReauthTest);

TEST_F(RemoteActorCredentialSharingImplTest,
       ManualAuthentication_PreconditionsFailClosedWithoutDialog) {
  base::test::ScopedFeatureList enable_manual_auth(
      features::kRemoteActorManualAuthentication);
  using Result = chrome::mojom::RequestAgentAuthenticationResult;

  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow();
  const std::string gaia = account_info_.GetGaiaId().ToString();

  // Pass a mismatched `gaia_id` for guards ordered before identity checks so
  // bypassing any guard surfaces `kAccountMismatch` instead of passing
  // vacuously.

  // Missing transient user activation returns opaque kFailed.
  EXPECT_EQ(RequestManualAuth(remote, "wrong_gaia_id", "example.com",
                              "task_no_activation",
                              /*default_save_to_gpm=*/false,
                              /*simulate_user_activation=*/false),
            Result::kFailed);

  // Background / hidden tab returns opaque kFailed.
  {
    web_contents()->WasHidden();
    EXPECT_EQ(RequestManualAuth(remote, "wrong_gaia_id"), Result::kFailed);
    web_contents()->WasShown();
  }

  // Google/Gaia domain returns opaque kFailed.
  EXPECT_EQ(RequestManualAuth(remote, "wrong_gaia_id", "accounts.google.com",
                              "task_gaia"),
            Result::kFailed);

  // Enterprise policy disabled returns opaque kFailed and logs
  // kBlockedByPolicy.
  {
    base::HistogramTester histograms;
    profile()->GetTestingPrefService()->SetManagedPref(
        glic::prefs::kGlicSparkPolicySettings,
        base::Value(
            static_cast<int>(glic::prefs::GlicSparkPolicyState::kDisabled)));
    EXPECT_EQ(RequestManualAuth(remote, "wrong_gaia_id"), Result::kFailed);
    profile()->GetTestingPrefService()->RemoveManagedPref(
        glic::prefs::kGlicSparkPolicySettings);
    histograms.ExpectUniqueSample(
        kManualAuthResultHistogram,
        RemoteActorManualAuthenticationResult::kBlockedByPolicy, 1);
    histograms.ExpectUniqueSample(
        kManualAuthGeminiResultHistogram,
        RemoteActorManualAuthenticationResult::kBlockedByPolicy, 1);
  }

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
  // Per-profile PasswordManagerBlocklist blocks target domain with opaque
  // kFailed for a matching profile, but runs after identity checks so a
  // mismatched account returns kAccountMismatch without checking this
  // profile's blocklist.
  SetPasswordManagerBlocklist("blocked.example");
  EXPECT_EQ(RequestManualAuth(remote, gaia, "blocked.example"),
            Result::kFailed);
  EXPECT_EQ(RequestManualAuth(remote, "wrong_gaia_id", "blocked.example"),
            Result::kAccountMismatch);
  SetPasswordManagerBlocklist(std::nullopt);
#endif

  // Off-the-record (Incognito) profile collapses into `kAccountMismatch`
  // alongside signed-out and wrong-profile states (while disabled enterprise
  // policy still returns opaque `kFailed`).
  {
    TestingProfile* otr_profile =
        TestingProfile::Builder().BuildIncognito(profile());
    std::unique_ptr<content::WebContents> otr_contents =
        content::WebContentsTester::CreateTestWebContents(otr_profile, nullptr);
    autofill::ChromeAutofillClient::CreateForWebContents(otr_contents.get());
    ChromePasswordManagerClient::CreateForWebContents(otr_contents.get());
    otr_contents->WasShown();
    content::NavigationSimulator::NavigateAndCommitFromBrowser(
        otr_contents.get(), GURL(kGeminiOrigin));
    content::RenderFrameHost* otr_rfh = otr_contents->GetPrimaryMainFrame();
    content::RenderFrameHostTester::For(otr_rfh)
        ->InitializeRenderFrameIfNeeded();
    mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing>
        otr_remote = BindForFrame(otr_rfh);
    EXPECT_EQ(RequestManualAuth(otr_remote, gaia, "example.com", "task_otr",
                                /*default_save_to_gpm=*/false,
                                /*simulate_user_activation=*/true, otr_rfh),
              Result::kAccountMismatch);

    // Disabled enterprise policy takes precedence over OTR and returns opaque
    // kFailed.
    profile()->GetTestingPrefService()->SetManagedPref(
        glic::prefs::kGlicSparkPolicySettings,
        base::Value(
            static_cast<int>(glic::prefs::GlicSparkPolicyState::kDisabled)));
    EXPECT_EQ(RequestManualAuth(otr_remote, gaia, "example.com", "task_otr_pol",
                                /*default_save_to_gpm=*/false,
                                /*simulate_user_activation=*/true, otr_rfh),
              Result::kFailed);
    profile()->GetTestingPrefService()->RemoveManagedPref(
        glic::prefs::kGlicSparkPolicySettings);

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
    // Per-profile PasswordManagerBlocklist runs after OTR/identity checks, so
    // an OTR request still returns kAccountMismatch.
    SetPasswordManagerBlocklist("blocked.example");
    EXPECT_EQ(
        RequestManualAuth(otr_remote, gaia, "blocked.example", "task_otr_blk",
                          /*default_save_to_gpm=*/false,
                          /*simulate_user_activation=*/true, otr_rfh),
        Result::kAccountMismatch);
    SetPasswordManagerBlocklist(std::nullopt);
#endif
  }

  EXPECT_EQ(manual_entry_dialog_shown_count_, 0);
}

TEST_F(RemoteActorCredentialSharingImplTest,
       ManualAuthentication_CancelAndConcurrentGuard) {
  base::test::ScopedFeatureList enable_manual_auth(
      features::kRemoteActorManualAuthentication);
  using Result = chrome::mojom::RequestAgentAuthenticationResult;

  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow();
  const std::string gaia = account_info_.GetGaiaId().ToString();

  // Consumes transient user activation and opens the dialog.
  base::test::TestFuture<Result> first_result =
      StartManualAuthAndWaitForDialog(remote, gaia, "example.com", "task_1",
                                      /*default_save_to_gpm=*/true);
  EXPECT_FALSE(main_rfh()->HasTransientUserActivation());
  ASSERT_NE(last_manual_entry_dialog_controller_, nullptr);
  EXPECT_TRUE(last_manual_entry_dialog_controller_->shown());
  EXPECT_EQ(last_manual_entry_dialog_controller_->target_origin(),
            url::Origin::Create(GURL("https://example.com")));
  EXPECT_EQ(last_manual_entry_dialog_controller_->default_save_to_gpm(), true);

  // Concurrent request while dialog is open returns opaque kFailed.
  EXPECT_EQ(RequestManualAuth(remote, "wrong_gaia_id", "example.com", "task_2"),
            Result::kFailed);
  EXPECT_EQ(manual_entry_dialog_shown_count_, 1);

  // Dismissing the dialog resolves with kCancelled without touching Passbox or
  // GPM.
  EXPECT_CALL(*mock_sharing_service_, SharePassword).Times(0);
  last_manual_entry_dialog_controller_->Cancel();
  EXPECT_EQ(first_result.Get(), Result::kCancelled);
  EXPECT_TRUE(GetAllLoginsSync(profile_store_.get()).empty());

  // Disabling `kRemoteActorCredentialSharingRequireUserActivation` does not
  // relax manual authentication because it uses its own default-enabled flag.
  {
    base::test::ScopedFeatureList disable_sharing_user_activation;
    disable_sharing_user_activation.InitAndDisableFeature(
        features::kRemoteActorCredentialSharingRequireUserActivation);
    ASSERT_FALSE(main_rfh()->HasTransientUserActivation());
    EXPECT_EQ(RequestManualAuth(remote, gaia, "example.com", "task_still_gated",
                                /*default_save_to_gpm=*/false,
                                /*simulate_user_activation=*/false),
              Result::kFailed);
    EXPECT_EQ(manual_entry_dialog_shown_count_, 1);
  }

  // When `kRemoteActorManualAuthenticationRequireUserActivation` is disabled, a
  // gestureless request succeeds and opens the dialog.
  {
    base::test::ScopedFeatureList disable_user_activation;
    disable_user_activation.InitAndDisableFeature(
        features::kRemoteActorManualAuthenticationRequireUserActivation);
    ASSERT_FALSE(main_rfh()->HasTransientUserActivation());
    base::test::TestFuture<Result> gestureless_result =
        StartManualAuthAndWaitForDialog(remote, gaia, "example.com",
                                        "task_no_gesture",
                                        /*default_save_to_gpm=*/false,
                                        /*simulate_user_activation=*/false);
    ASSERT_NE(last_manual_entry_dialog_controller_, nullptr);
    last_manual_entry_dialog_controller_->Cancel();
    EXPECT_EQ(gestureless_result.Get(), Result::kCancelled);
  }
}

TEST_F(RemoteActorCredentialSharingImplTest,
       ManualAuthentication_NavigationDuringNeverSavedCheckAndDestroy) {
  base::test::ScopedFeatureList enable_manual_auth(
      features::kRemoteActorManualAuthentication);
  using Result = chrome::mojom::RequestAgentAuthenticationResult;

  // 1. Navigating the frame away while
  //    `RemoteActorManualAuthFlow::NeverSavedChecker` is genuinely in flight
  //    must not show the dialog over the new document.
  {
    mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
        SetUpAndBindFlow();
    SimulateTransientUserActivation();
    content::RenderFrameHost* old_rfh = main_rfh();
    RemoteActorCredentialSharingImpl* impl =
        RemoteActorCredentialSharingImpl::GetForCurrentDocument(old_rfh);
    ASSERT_NE(impl, nullptr);
    const std::string gaia = account_info_.GetGaiaId().ToString();
    base::test::TestFuture<Result> result;
    impl->RequestAgentManualAuthentication(
        chrome::mojom::RequestAgentManualAuthenticationOptions::New(
            gaia, "example.com", "task_nav", /*default_save_to_gpm=*/true),
        result.GetCallback());
    // Keep `old_rfh` alive in pending deletion deterministically regardless of
    // BackForwardCache settings so
    // `RemoteActorManualAuthFlow::OnNeverSavedChecked()` executes.
    content::LeaveInPendingDeletionState(old_rfh);
    NavigateAndCommit(GURL("https://other.example/"));
    EXPECT_EQ(result.Get(), Result::kFailed);
    EXPECT_EQ(manual_entry_dialog_shown_count_, 0);
  }

  // 2. Destroying the WebContents while `RemoteActorManualAuthFlow`'s dialog is
  //    open must tear down cleanly without re-entering `OnDialogResult()` or
  //    invoking the callback.
  {
    mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
        SetUpAndBindFlow(GURL(kGeminiOrigin), /*sign_in=*/false);
    SimulateTransientUserActivation();
    RemoteActorCredentialSharingImpl* impl =
        RemoteActorCredentialSharingImpl::GetForCurrentDocument(main_rfh());
    ASSERT_NE(impl, nullptr);
    const std::string gaia = account_info_.GetGaiaId().ToString();
    base::test::TestFuture<void> shown_future;
    manual_entry_dialog_shown_quit_closure_ = shown_future.GetCallback();
    base::test::TestFuture<Result> result;
    impl->RequestAgentManualAuthentication(
        chrome::mojom::RequestAgentManualAuthenticationOptions::New(
            gaia, "example.com", "task_destroy", /*default_save_to_gpm=*/false),
        result.GetCallback());
    ASSERT_TRUE(shown_future.Wait());
    ASSERT_NE(last_manual_entry_dialog_controller_, nullptr);
    DeleteContents();
    task_environment()->RunUntilIdle();
    EXPECT_FALSE(result.IsReady());
    EXPECT_EQ(last_manual_entry_dialog_controller_, nullptr);
  }
}

TEST_F(RemoteActorCredentialSharingImplTest,
       ManualAuthentication_DirectSaveOverwriteAndUploadFailure) {
  base::test::ScopedFeatureList enable_manual_auth;
  enable_manual_auth.InitWithFeatures(
      /*enabled_features=*/{features::kRemoteActorManualAuthentication},
      /*disabled_features=*/{
          features::kRemoteActorCredentialSharingSaveNewCredential,
          features::kRemoteActorCredentialSharingUploadNewCredential});
  using Result = chrome::mojom::RequestAgentAuthenticationResult;
  using ShareParams = RemoteActorCredentialSharingService::ShareParameters;

  // Verify default-unchecked save_to_gpm on dialog result.
  RemoteActorManualEntryDialogResult default_dialog_result;
  EXPECT_FALSE(default_dialog_result.save_to_gpm);

  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow();
  const std::string gaia = account_info_.GetGaiaId().ToString();

  // 1. Even when caller passes `default_save_to_gpm = false`, toggle is shown
  //    OFF when GPM preconditions are met; user opting in uploads to Passbox
  //    AND saves to GPM.
  {
    base::test::TestFuture<Result> result = StartManualAuthAndWaitForDialog(
        remote, gaia, "savegpm.example", "task_gpm",
        /*default_save_to_gpm=*/false);
    ASSERT_NE(last_manual_entry_dialog_controller_, nullptr);
    EXPECT_EQ(last_manual_entry_dialog_controller_->default_save_to_gpm(),
              false);

    EXPECT_CALL(
        *mock_sharing_service_,
        SharePassword(
            testing::AllOf(testing::Field(&ShareParams::task_id, "task_gpm"),
                           testing::Field(&ShareParams::web_origin,
                                          "https://savegpm.example")),
            _))
        .WillOnce(base::test::RunOnceCallback<1>(true));
    last_manual_entry_dialog_controller_->Submit(u"alice", u"secret123",
                                                 /*save_to_gpm=*/true);
    EXPECT_EQ(result.Get(), Result::kSuccess);

    const TestPasswordStore::PasswordMap stored =
        GetAllLoginsSync(profile_store_.get());
    ASSERT_TRUE(stored.contains("https://savegpm.example/"));
    EXPECT_EQ(stored.at("https://savegpm.example/")[0].username_value,
              u"alice");
    EXPECT_EQ(stored.at("https://savegpm.example/")[0].password_value,
              u"secret123");
  }

  // 2. Submitting with `save_to_gpm = true` for an existing `(site, username)`
  //    uploads to Passbox AND directly overwrites the existing GPM entry.
  {
    base::test::TestFuture<Result> result = StartManualAuthAndWaitForDialog(
        remote, gaia, "savegpm.example", "task_upd",
        /*default_save_to_gpm=*/true);
    ASSERT_NE(last_manual_entry_dialog_controller_, nullptr);
    EXPECT_EQ(last_manual_entry_dialog_controller_->default_save_to_gpm(),
              true);

    EXPECT_CALL(
        *mock_sharing_service_,
        SharePassword(testing::Field(&ShareParams::task_id, "task_upd"), _))
        .WillOnce(base::test::RunOnceCallback<1>(true));
    last_manual_entry_dialog_controller_->Submit(u"alice", u"updated_pw",
                                                 /*save_to_gpm=*/true);
    EXPECT_EQ(result.Get(), Result::kSuccess);

    const TestPasswordStore::PasswordMap stored =
        GetAllLoginsSync(profile_store_.get());
    ASSERT_EQ(stored.at("https://savegpm.example/").size(), 1u);
    EXPECT_EQ(stored.at("https://savegpm.example/")[0].password_value,
              u"updated_pw");
  }

  // 3. Submitting with `save_to_gpm = false` leaves GPM untouched and uploads
  //    to Passbox only.
  {
    base::test::TestFuture<Result> result = StartManualAuthAndWaitForDialog(
        remote, gaia, "passboxonly.example", "task_pb",
        /*default_save_to_gpm=*/false);
    ASSERT_NE(last_manual_entry_dialog_controller_, nullptr);
    EXPECT_EQ(last_manual_entry_dialog_controller_->default_save_to_gpm(),
              false);

    EXPECT_CALL(
        *mock_sharing_service_,
        SharePassword(testing::Field(&ShareParams::task_id, "task_pb"), _))
        .WillOnce(base::test::RunOnceCallback<1>(true));
    last_manual_entry_dialog_controller_->Submit(u"bob", u"pw456",
                                                 /*save_to_gpm=*/false);
    EXPECT_EQ(result.Get(), Result::kSuccess);

    const TestPasswordStore::PasswordMap stored =
        GetAllLoginsSync(profile_store_.get());
    EXPECT_FALSE(stored.contains("https://passboxonly.example/"));
  }

  // 4. Passbox upload failure returns kUploadFailed.
  {
    base::test::TestFuture<Result> result = StartManualAuthAndWaitForDialog(
        remote, gaia, "uploadfail.example", "task_fail",
        /*default_save_to_gpm=*/false);

    EXPECT_CALL(*mock_sharing_service_, SharePassword)
        .WillOnce(base::test::RunOnceCallback<1>(false));
    last_manual_entry_dialog_controller_->Submit(u"bob", u"pw456",
                                                 /*save_to_gpm=*/false);
    EXPECT_EQ(result.Get(), Result::kUploadFailed);
  }
}

TEST_F(RemoteActorCredentialSharingImplTest,
       ManualAuthentication_HidesSaveToggleWhenGpmPreconditionsUnmet) {
  base::test::ScopedFeatureList enable_manual_auth(
      features::kRemoteActorManualAuthentication);

  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow();

  // 1. User `kCredentialsEnableService = false` hides toggle; Passbox succeeds.
  profile()->GetPrefs()->SetBoolean(prefs::kCredentialsEnableService, false);
  ExpectHiddenManualAuthToggleAndPassboxSuccess(remote, "prefoff.example",
                                                /*default_save_to_gpm=*/true,
                                                /*submit_save_to_gpm=*/false);
  profile()->GetPrefs()->SetBoolean(prefs::kCredentialsEnableService, true);

  // 2. Managed `kCredentialsEnableService = false` hides toggle & blocks GPM.
  profile()->GetTestingPrefService()->SetManagedPref(
      prefs::kCredentialsEnableService, base::Value(false));
  ExpectHiddenManualAuthToggleAndPassboxSuccess(remote, "managedoff.example",
                                                /*default_save_to_gpm=*/true,
                                                /*submit_save_to_gpm=*/true);
  EXPECT_FALSE(GetAllLoginsSync(profile_store_.get())
                   .contains("https://managedoff.example/"));
  profile()->GetTestingPrefService()->RemoveManagedPref(
      prefs::kCredentialsEnableService);

  // 3. "Never saved" (`blocked_by_user`) hides toggle even with default=false.
  StoredCredential never_saved;
  never_saved.url = GURL("https://neversaved.example/");
  never_saved.signon_realm = "https://neversaved.example/";
  never_saved.blocked_by_user = true;
  base::test::TestFuture<void> added;
  profile_store_->AddLogin(std::move(never_saved), added.GetCallback());
  ASSERT_TRUE(added.Wait());
  ExpectHiddenManualAuthToggleAndPassboxSuccess(remote, "neversaved.example",
                                                /*default_save_to_gpm=*/false,
                                                /*submit_save_to_gpm=*/true);
  const TestPasswordStore::PasswordMap stored =
      GetAllLoginsSync(profile_store_.get());
  ASSERT_EQ(stored.at("https://neversaved.example/").size(), 1u);
  EXPECT_TRUE(stored.at("https://neversaved.example/")[0].blocked_by_user);

  // 4. Sync/account storage disabled hides toggle; Passbox succeeds.
  SetSyncActive(false);
  ExpectHiddenManualAuthToggleAndPassboxSuccess(remote, "nosync.example",
                                                /*default_save_to_gpm=*/true,
                                                /*submit_save_to_gpm=*/true);
  EXPECT_FALSE(GetAllLoginsSync(profile_store_.get())
                   .contains("https://nosync.example/"));
  SetSyncActive(true);

  // 5. `GetLogins()` backend error hides toggle; Passbox succeeds.
  profile_store_->ReturnErrorOnRequest(
      PasswordStoreBackendError(PasswordStoreBackendErrorType::kUncategorized));
  profile_store_->SetError(ActionableError::kNoError);
  ExpectHiddenManualAuthToggleAndPassboxSuccess(remote, "storeerr.example",
                                                /*default_save_to_gpm=*/true,
                                                /*submit_save_to_gpm=*/false);
  profile_store_->ReturnErrorOnRequest(std::nullopt);

  // 6. Unsaveable store error (`kInactionable`, e.g., shutting-down store)
  //    hides toggle pre-dialog without hanging `GetLogins()`; Passbox succeeds.
  profile_store_->SetError(ActionableError::kInactionable);
  ExpectHiddenManualAuthToggleAndPassboxSuccess(remote, "unready.example",
                                                /*default_save_to_gpm=*/true,
                                                /*submit_save_to_gpm=*/false);
  profile_store_->SetError(ActionableError::kNoError);

  // 7. Locked vault (trusted vault key required) hides toggle and uploads to
  //    Passbox only with 0 GPM writes.
  SetVaultLocked(true);
  ExpectHiddenManualAuthToggleAndPassboxSuccess(remote, "trustedvault.example",
                                                /*default_save_to_gpm=*/true,
                                                /*submit_save_to_gpm=*/false);
  EXPECT_FALSE(GetAllLoginsSync(profile_store_.get())
                   .contains("https://trustedvault.example/"));
  SetVaultLocked(false);

  // 8. Locked vault (custom passphrase required) hides toggle and uploads to
  //    Passbox only with 0 GPM writes.
  SetPassphraseRequired(true);
  ExpectHiddenManualAuthToggleAndPassboxSuccess(remote, "passphrase.example",
                                                /*default_save_to_gpm=*/true,
                                                /*submit_save_to_gpm=*/false);
  EXPECT_FALSE(GetAllLoginsSync(profile_store_.get())
                   .contains("https://passphrase.example/"));
  SetPassphraseRequired(false);
}

TEST_F(RemoteActorCredentialSharingImplTest,
       ManualAuthentication_MapsIdentityReasonsAndSupportsSearch) {
  base::test::ScopedFeatureList enable_features;
  enable_features.InitWithFeatures(
      /*enabled_features=*/{features::kRemoteActorManualAuthentication,
                            features::kRemoteActorManualAuthenticationSearch,
                            features::kRemoteActorCredentialSharingSearch},
      /*disabled_features=*/{});
  using Result = chrome::mojom::RequestAgentAuthenticationResult;
  using ShareParams = RemoteActorCredentialSharingService::ShareParameters;

  // 1. Not signed in -> kAccountMismatch (before dialog or per-profile
  //    blocklist).
  {
    mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
        SetUpAndBindFlow(GURL(kGeminiOrigin), /*sign_in=*/false);
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
    SetPasswordManagerBlocklist("example.com");
#endif
    EXPECT_EQ(RequestManualAuth(remote, "gaia_unsigned", "example.com",
                                "task_unsigned"),
              Result::kAccountMismatch);
    EXPECT_EQ(manual_entry_dialog_shown_count_, 0);
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
    SetPasswordManagerBlocklist(std::nullopt);
#endif
  }

  // 2. Profile mismatch -> kAccountMismatch (before dialog).
  {
    mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
        SetUpAndBindFlow(GURL(kGeminiOrigin), /*sign_in=*/true);
    EXPECT_EQ(RequestManualAuth(remote, "wrong_gaia_id", "example.com",
                                "task_mismatch"),
              Result::kAccountMismatch);
    EXPECT_EQ(manual_entry_dialog_shown_count_, 0);
  }

  // 3. Search origin derives Search RemoteActorConfig.
  {
    mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
        SetUpAndBindFlow(GURL(kSearchOrigin), /*sign_in=*/false);
    const RemoteActorConfig search_config =
        GetRemoteActorConfig(RemoteActorType::kSearch);

    base::test::TestFuture<Result> result = StartManualAuthAndWaitForDialog(
        remote, account_info_.GetGaiaId().ToString(), "searchsite.example",
        "task_search", /*default_save_to_gpm=*/false);
    ASSERT_NE(last_manual_entry_dialog_controller_, nullptr);

    EXPECT_CALL(
        *mock_sharing_service_,
        SharePassword(testing::AllOf(
                          testing::Field(&ShareParams::actor_oauth_client_id,
                                         search_config.oauth_client_id),
                          testing::Field(&ShareParams::task_namespace_id,
                                         std::optional<int>(
                                             search_config.task_namespace_id)),
                          testing::Field(&ShareParams::task_id, "task_search")),
                      _))
        .WillOnce(base::test::RunOnceCallback<1>(true));
    last_manual_entry_dialog_controller_->Submit(u"searchuser", u"searchpw",
                                                 /*save_to_gpm=*/false);
    EXPECT_EQ(result.Get(), Result::kSuccess);
  }

  // 4. Persistent auth error mid-dialog maps to `kAccountMismatch` with 0
  //    Passbox writes.
  {
    mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
        SetUpAndBindFlow(GURL(kGeminiOrigin), /*sign_in=*/false);
    base::test::TestFuture<Result> result = StartManualAuthAndWaitForDialog(
        remote, account_info_.GetGaiaId().ToString(), "authmid.example",
        "task_authmid", /*default_save_to_gpm=*/false);
    ASSERT_NE(last_manual_entry_dialog_controller_, nullptr);

    ON_CALL(*mock_sync_service_, GetAuthError())
        .WillByDefault(
            Return(GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
                GoogleServiceAuthError::InvalidGaiaCredentialsReason::
                    CREDENTIALS_REJECTED_BY_SERVER)));
    EXPECT_CALL(*mock_sharing_service_, SharePassword).Times(0);
    last_manual_entry_dialog_controller_->Submit(u"user", u"pw",
                                                 /*save_to_gpm=*/false);
    EXPECT_EQ(result.Get(), Result::kAccountMismatch);
    ON_CALL(*mock_sync_service_, GetAuthError())
        .WillByDefault(Return(GoogleServiceAuthError::AuthErrorNone()));
  }

  // 5. Vault locking mid-dialog degrades cleanly to Passbox-only (`kSuccess`,
  //    0 GPM writes).
  {
    mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
        SetUpAndBindFlow(GURL(kGeminiOrigin), /*sign_in=*/false);
    base::test::TestFuture<Result> result = StartManualAuthAndWaitForDialog(
        remote, account_info_.GetGaiaId().ToString(), "vaultmid.example",
        "task_vaultmid", /*default_save_to_gpm=*/true);
    ASSERT_NE(last_manual_entry_dialog_controller_, nullptr);

    SetVaultLocked(true);
    EXPECT_CALL(*mock_sharing_service_, SharePassword)
        .WillOnce(base::test::RunOnceCallback<1>(true));
    last_manual_entry_dialog_controller_->Submit(u"user", u"pw",
                                                 /*save_to_gpm=*/true);
    EXPECT_EQ(result.Get(), Result::kSuccess);
    EXPECT_FALSE(GetAllLoginsSync(profile_store_.get())
                     .contains("https://vaultmid.example/"));
    SetVaultLocked(false);
  }
}

TEST_F(RemoteActorCredentialSharingImplTest,
       ManualAuthentication_FailedToShowAndReceiverDisconnect) {
  base::test::ScopedFeatureList enable_manual_auth(
      features::kRemoteActorManualAuthentication);
  using Result = chrome::mojom::RequestAgentAuthenticationResult;

  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow();
  const std::string gaia = account_info_.GetGaiaId().ToString();

  // 1. Missing modal host (`kFailedToShow`) maps to `kFailed`, not
  // `kCancelled`, and logs `kOtherError`.
  {
    base::HistogramTester histograms;
    base::test::TestFuture<Result> result = StartManualAuthAndWaitForDialog(
        remote, gaia, "nohost.example", "task_nohost",
        /*default_save_to_gpm=*/true);
    ASSERT_NE(last_manual_entry_dialog_controller_, nullptr);
    last_manual_entry_dialog_controller_->FailToShow();
    EXPECT_EQ(result.Get(), Result::kFailed);
    histograms.ExpectUniqueSample(
        kManualAuthResultHistogram,
        RemoteActorManualAuthenticationResult::kOtherError, 1);
    histograms.ExpectUniqueSample(
        kManualAuthGeminiResultHistogram,
        RemoteActorManualAuthenticationResult::kOtherError, 1);
  }

  // 2. Renderer disconnect (e.g., renderer crash / Sad Tab) closes the open
  //    manual entry dialog cleanly without crashing or leaving it orphaned.
  {
    base::test::TestFuture<Result> result = StartManualAuthAndWaitForDialog(
        remote, gaia, "crash.example", "task_crash",
        /*default_save_to_gpm=*/true);
    ASSERT_NE(last_manual_entry_dialog_controller_, nullptr);
    remote.reset();
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return last_manual_entry_dialog_controller_ == nullptr; }));
    EXPECT_FALSE(result.IsReady());
  }

  // 3. Renderer disconnect while the credential selection dialog is open also
  //    closes the selection dialog cleanly without crashing.
  {
    mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing>
        share_remote = SetUpAndBindFlow(GURL(kGeminiOrigin), /*sign_in=*/false);
    AddProfileLogin();
    base::test::TestFuture<bool> share_result =
        StartAuthAndWaitForDialog(share_remote, "actor_disconnect");
    ASSERT_NE(last_dialog_controller_, nullptr);
    share_remote.reset();
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return last_dialog_controller_ == nullptr; }));
    EXPECT_FALSE(share_result.IsReady());
  }

  // 4. Renderer disconnect while `RemoteActorManualAuthFlow::NeverSavedChecker`
  //    (`GetLogins()`) is in flight cancels the pending lookup so no orphaned
  //    modal dialog opens once `GetLogins()` completes.
  {
    mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing>
        lookup_remote =
            SetUpAndBindFlow(GURL(kGeminiOrigin), /*sign_in=*/false);
    const int shown_before = manual_entry_dialog_shown_count_;
    base::test::TestFuture<Result> lookup_result;
    SimulateTransientUserActivation();
    lookup_remote->RequestAgentManualAuthentication(
        chrome::mojom::RequestAgentManualAuthenticationOptions::New(
            gaia, "disconnectlookup.example", "task_disconnect_lookup",
            /*default_save_to_gpm=*/true),
        lookup_result.GetCallback());
    lookup_remote.reset();
    // Drain Mojo dispatch, `OnReceiverDisconnected()`, and
    // `TestPasswordStore`'s `GetLogins()` reply so any uncancelled lookup would
    // have shown the dialog.
    task_environment()->RunUntilIdle();
    EXPECT_FALSE(main_rfh()->HasTransientUserActivation());
    EXPECT_EQ(manual_entry_dialog_shown_count_, shown_before);
    EXPECT_EQ(last_manual_entry_dialog_controller_, nullptr);
    EXPECT_FALSE(lookup_result.IsReady());
  }

  // 5. Renderer disconnect while the upload is already in flight lets the
  //    saving controller finish (including the GPM write) and clears the flow
  //    once `SharePassword()` completes.
  {
    mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing>
        upload_remote =
            SetUpAndBindFlow(GURL(kGeminiOrigin), /*sign_in=*/false);
    base::test::TestFuture<Result> upload_result =
        StartManualAuthAndWaitForDialog(upload_remote, gaia,
                                        "uploaddisconnect.example",
                                        "task_upload_disconnect",
                                        /*default_save_to_gpm=*/true);
    ASSERT_NE(last_manual_entry_dialog_controller_, nullptr);

    base::OnceCallback<void(bool)> share_callback;
    EXPECT_CALL(*mock_sharing_service_, SharePassword)
        .WillOnce([&share_callback](const auto&,
                                    base::OnceCallback<void(bool)> callback) {
          share_callback = std::move(callback);
        });
    last_manual_entry_dialog_controller_->Submit(u"user", u"pw",
                                                 /*save_to_gpm=*/true);
    ASSERT_TRUE(
        base::test::RunUntil([&]() { return !share_callback.is_null(); }));

    upload_remote.reset();
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return !RemoteActorCredentialSharingImpl::GetForCurrentDocument(
                  main_rfh())
                  ->is_bound_for_testing();
    }));

    // While the upload is still in flight, a new receiver sees it as active.
    base::HistogramTester upload_histograms;
    mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing>
        rebound_remote;
    RemoteActorCredentialSharingImpl::BindReceiver(
        rebound_remote.BindNewEndpointAndPassDedicatedReceiver(), main_rfh());
    EXPECT_EQ(RequestManualAuth(rebound_remote, gaia, "afterupload.example",
                                "task_concurrent",
                                /*default_save_to_gpm=*/false),
              Result::kFailed);
    upload_histograms.ExpectUniqueSample(
        kManualAuthResultHistogram,
        RemoteActorManualAuthenticationResult::kRequestAlreadyInProgress, 1);

    std::move(share_callback).Run(true);
    // `AddLogin()` is queued synchronously above, so this round-trip waits for
    // it and drains the completion reply that clears `manual_auth_flow_`.
    EXPECT_TRUE(GetAllLoginsSync(profile_store_.get())
                    .contains("https://uploaddisconnect.example/"));
    EXPECT_FALSE(upload_result.IsReady());
    upload_histograms.ExpectBucketCount(
        kManualAuthResultHistogram,
        RemoteActorManualAuthenticationResult::kSuccess, 1);
    upload_histograms.ExpectBucketCount(
        kManualAuthResultHistogram,
        RemoteActorManualAuthenticationResult::kCancelled, 0);
    upload_histograms.ExpectTotalCount(kManualAuthResultHistogram, 2);

    // Once the upload finishes, the flow is cleared and a new request works.
    base::test::TestFuture<Result> next_result =
        StartManualAuthAndWaitForDialog(rebound_remote, gaia,
                                        "afterupload.example", "task_after",
                                        /*default_save_to_gpm=*/false);
    ASSERT_NE(last_manual_entry_dialog_controller_, nullptr);
    last_manual_entry_dialog_controller_->Cancel();
    EXPECT_EQ(next_result.Get(), Result::kCancelled);
  }
}

TEST_F(RemoteActorCredentialSharingImplTest,
       ManualAuthentication_MidGetLoginsAndMidDialogStateFlips) {
  base::test::ScopedFeatureList enable_manual_auth(
      features::kRemoteActorManualAuthentication);
  using Result = chrome::mojom::RequestAgentAuthenticationResult;

  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow();
  const std::string gaia = account_info_.GetGaiaId().ToString();

  // 1. Mid-dialog user `kCredentialsEnableService = false` still uploads to
  //    Passbox (`kSuccess`) but suppresses the GPM write.
  {
    base::test::TestFuture<Result> result = StartManualAuthAndWaitForDialog(
        remote, gaia, "midpref.example", "task_midpref",
        /*default_save_to_gpm=*/true);
    ASSERT_NE(last_manual_entry_dialog_controller_, nullptr);
    EXPECT_EQ(last_manual_entry_dialog_controller_->default_save_to_gpm(),
              true);

    profile()->GetPrefs()->SetBoolean(prefs::kCredentialsEnableService, false);
    EXPECT_CALL(*mock_sharing_service_, SharePassword)
        .WillOnce(base::test::RunOnceCallback<1>(true));
    last_manual_entry_dialog_controller_->Submit(u"alice", u"pw_midpref",
                                                 /*save_to_gpm=*/true);
    EXPECT_EQ(result.Get(), Result::kSuccess);
    EXPECT_FALSE(GetAllLoginsSync(profile_store_.get())
                     .contains("https://midpref.example/"));
    profile()->GetPrefs()->SetBoolean(prefs::kCredentialsEnableService, true);
  }

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
  // 2. Mid-dialog enterprise `PasswordManagerBlocklist` update rejects with
  //    `kFailed` and performs 0 Passbox or GPM writes.
  {
    base::test::TestFuture<Result> result = StartManualAuthAndWaitForDialog(
        remote, gaia, "midblock.example", "task_midblock",
        /*default_save_to_gpm=*/true);
    ASSERT_NE(last_manual_entry_dialog_controller_, nullptr);
    SetPasswordManagerBlocklist("midblock.example");
    EXPECT_CALL(*mock_sharing_service_, SharePassword).Times(0);
    last_manual_entry_dialog_controller_->Submit(u"alice", u"pw_midblock",
                                                 /*save_to_gpm=*/true);
    EXPECT_EQ(result.Get(), Result::kFailed);
    EXPECT_FALSE(GetAllLoginsSync(profile_store_.get())
                     .contains("https://midblock.example/"));
    SetPasswordManagerBlocklist(std::nullopt);
  }
#endif

  // 3. Submitting an empty or oversized password from the dialog fails closed
  //    with `kFailed` and 0 Passbox writes.
  for (const std::u16string& bad_password :
       {std::u16string(),
        std::u16string(kMaxSaveAgentPasswordCredentialFieldLength + 1, u'p')}) {
    base::test::TestFuture<Result> result = StartManualAuthAndWaitForDialog(
        remote, gaia, "badpw.example", "task_badpw",
        /*default_save_to_gpm=*/false);
    ASSERT_NE(last_manual_entry_dialog_controller_, nullptr);
    EXPECT_CALL(*mock_sharing_service_, SharePassword).Times(0);
    last_manual_entry_dialog_controller_->Submit(u"alice", bad_password,
                                                 /*save_to_gpm=*/false);
    EXPECT_EQ(result.Get(), Result::kFailed);
  }

  RemoteActorCredentialSharingImpl* impl =
      RemoteActorCredentialSharingImpl::GetForCurrentDocument(main_rfh());
  ASSERT_NE(impl, nullptr);

  // 4. Mid-`GetLogins()` vault lock hides the Save-to-GPM toggle when the
  //    dialog opens rather than failing the request.
  {
    SimulateTransientUserActivation();
    base::test::TestFuture<Result> result;
    impl->RequestAgentManualAuthentication(
        chrome::mojom::RequestAgentManualAuthenticationOptions::New(
            gaia, "midvault.example", "task_midvault",
            /*default_save_to_gpm=*/true),
        result.GetCallback());
    SetVaultLocked(true);
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return last_manual_entry_dialog_controller_ != nullptr; }));
    EXPECT_EQ(last_manual_entry_dialog_controller_->default_save_to_gpm(),
              std::nullopt);
    last_manual_entry_dialog_controller_->Cancel();
    EXPECT_EQ(result.Get(), Result::kCancelled);
    SetVaultLocked(false);
  }

  // 5. Mid-`GetLogins()` tab hiding aborts with `kFailed` and 0 dialogs.
  {
    SimulateTransientUserActivation();
    const int before_count = manual_entry_dialog_shown_count_;
    base::test::TestFuture<Result> result;
    impl->RequestAgentManualAuthentication(
        chrome::mojom::RequestAgentManualAuthenticationOptions::New(
            gaia, "midhide.example", "task_midhide",
            /*default_save_to_gpm=*/true),
        result.GetCallback());
    web_contents()->WasHidden();
    EXPECT_EQ(result.Get(), Result::kFailed);
    EXPECT_EQ(manual_entry_dialog_shown_count_, before_count);
    web_contents()->WasShown();
  }

  // 6. Mid-`GetLogins()` user `kCredentialsEnableService = false` hides the
  //    toggle when the dialog opens.
  {
    SimulateTransientUserActivation();
    base::test::TestFuture<Result> result;
    impl->RequestAgentManualAuthentication(
        chrome::mojom::RequestAgentManualAuthenticationOptions::New(
            gaia, "midgetlogins-pref.example", "task_midgetlogins",
            /*default_save_to_gpm=*/true),
        result.GetCallback());
    profile()->GetPrefs()->SetBoolean(prefs::kCredentialsEnableService, false);
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return last_manual_entry_dialog_controller_ != nullptr; }));
    EXPECT_EQ(last_manual_entry_dialog_controller_->default_save_to_gpm(),
              std::nullopt);
    last_manual_entry_dialog_controller_->Cancel();
    EXPECT_EQ(result.Get(), Result::kCancelled);
    profile()->GetPrefs()->SetBoolean(prefs::kCredentialsEnableService, true);
  }
}

TEST_F(RemoteActorCredentialSharingImplTest,
       ManualAuthentication_RecordsResultHistograms) {
  base::test::ScopedFeatureList enable_manual_auth;
  enable_manual_auth.InitWithFeatures(
      {features::kRemoteActorManualAuthentication,
       features::kRemoteActorManualAuthenticationSearch,
       features::kRemoteActorCredentialSharingSearch},
      {});
  using MojoResult = chrome::mojom::RequestAgentAuthenticationResult;
  using UmaResult = RemoteActorManualAuthenticationResult;

  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow(GURL(kGeminiOrigin));
  const std::string gaia = account_info_.GetGaiaId().ToString();

  // Manual authentication must not pollute `saveAgentPassword` histograms.
  base::HistogramTester saving_histograms;

  // 1. Missing user activation -> kFailed without logging a Result sample
  //    (matching `RequestAgentAuthentication` and `SaveAgentPassword`).
  {
    base::HistogramTester histograms;
    EXPECT_EQ(RequestManualAuth(remote, gaia, "example.com", "task_no_act",
                                /*default_save_to_gpm=*/false,
                                /*simulate_user_activation=*/false),
              MojoResult::kFailed);
    histograms.ExpectTotalCount(kManualAuthResultHistogram, 0);
    histograms.ExpectTotalCount(kManualAuthGeminiResultHistogram, 0);
  }

  // 2. Wrong Gaia account -> kAccountMismatch.
  {
    base::HistogramTester histograms;
    EXPECT_EQ(RequestManualAuth(remote, "wrong_gaia_id", "example.com",
                                "task_mismatch"),
              MojoResult::kAccountMismatch);
    histograms.ExpectUniqueSample(kManualAuthResultHistogram,
                                  UmaResult::kAccountMismatch, 1);
    histograms.ExpectUniqueSample(kManualAuthGeminiResultHistogram,
                                  UmaResult::kAccountMismatch, 1);
  }

  // 3. Enterprise blocklist -> kBlockedByPolicy.
  {
    base::HistogramTester histograms;
    SetPasswordManagerBlocklist("blocked.example");
    EXPECT_EQ(
        RequestManualAuth(remote, gaia, "blocked.example", "task_blocklist"),
        MojoResult::kFailed);
    SetPasswordManagerBlocklist(std::nullopt);
    histograms.ExpectUniqueSample(kManualAuthResultHistogram,
                                  UmaResult::kBlockedByPolicy, 1);
    histograms.ExpectUniqueSample(kManualAuthGeminiResultHistogram,
                                  UmaResult::kBlockedByPolicy, 1);
  }

  // 4. Hidden WebContents -> kOtherError.
  {
    base::HistogramTester histograms;
    web_contents()->WasHidden();
    EXPECT_EQ(RequestManualAuth(remote, gaia, "example.com", "task_hidden"),
              MojoResult::kFailed);
    web_contents()->WasShown();
    histograms.ExpectUniqueSample(kManualAuthResultHistogram,
                                  UmaResult::kOtherError, 1);
    histograms.ExpectUniqueSample(kManualAuthGeminiResultHistogram,
                                  UmaResult::kOtherError, 1);
  }

  // 5. Concurrent request while dialog is open -> kRequestAlreadyInProgress;
  //    cancelling the open dialog -> kCancelled.
  {
    base::test::TestFuture<MojoResult> active_result =
        StartManualAuthAndWaitForDialog(remote, gaia, "example.com",
                                        "task_active",
                                        /*default_save_to_gpm=*/false);
    ASSERT_NE(last_manual_entry_dialog_controller_, nullptr);
    {
      base::HistogramTester concurrent_histograms;
      EXPECT_EQ(
          RequestManualAuth(remote, gaia, "example.com", "task_concurrent"),
          MojoResult::kFailed);
      concurrent_histograms.ExpectUniqueSample(
          kManualAuthResultHistogram, UmaResult::kRequestAlreadyInProgress, 1);
      concurrent_histograms.ExpectUniqueSample(
          kManualAuthGeminiResultHistogram,
          UmaResult::kRequestAlreadyInProgress, 1);
    }
    {
      base::HistogramTester cancel_histograms;
      last_manual_entry_dialog_controller_->Cancel();
      EXPECT_EQ(active_result.Get(), MojoResult::kCancelled);
      cancel_histograms.ExpectUniqueSample(kManualAuthResultHistogram,
                                           UmaResult::kCancelled, 1);
      cancel_histograms.ExpectUniqueSample(kManualAuthGeminiResultHistogram,
                                           UmaResult::kCancelled, 1);
    }
  }

  // 6. Upload failure -> kUploadFailed.
  {
    base::HistogramTester histograms;
    base::test::TestFuture<MojoResult> result = StartManualAuthAndWaitForDialog(
        remote, gaia, "uploadfail.example", "task_upload_fail",
        /*default_save_to_gpm=*/false);
    ASSERT_NE(last_manual_entry_dialog_controller_, nullptr);
    EXPECT_CALL(*mock_sharing_service_, SharePassword)
        .WillOnce(base::test::RunOnceCallback<1>(false));
    last_manual_entry_dialog_controller_->Submit(u"alice", u"pw",
                                                 /*save_to_gpm=*/false);
    EXPECT_EQ(result.Get(), MojoResult::kUploadFailed);
    histograms.ExpectUniqueSample(kManualAuthResultHistogram,
                                  UmaResult::kUploadFailed, 1);
    histograms.ExpectUniqueSample(kManualAuthGeminiResultHistogram,
                                  UmaResult::kUploadFailed, 1);
  }

  // 7. Renderer disconnect while dialog is open -> kCancelled (logged once
  //    from `~RemoteActorManualAuthFlow()`).
  {
    base::HistogramTester histograms;
    base::test::TestFuture<MojoResult> disconnected_result =
        StartManualAuthAndWaitForDialog(remote, gaia, "disconnect.example",
                                        "task_disconnect",
                                        /*default_save_to_gpm=*/false);
    ASSERT_NE(last_manual_entry_dialog_controller_, nullptr);
    remote.reset();
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return last_manual_entry_dialog_controller_ == nullptr; }));
    EXPECT_FALSE(disconnected_result.IsReady());
    histograms.ExpectUniqueSample(kManualAuthResultHistogram,
                                  UmaResult::kCancelled, 1);
    histograms.ExpectUniqueSample(kManualAuthGeminiResultHistogram,
                                  UmaResult::kCancelled, 1);
  }

  // 8. Search actor success -> kSuccess on aggregate + Search variant only.
  {
    base::HistogramTester histograms;
    mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing>
        search_remote =
            SetUpAndBindFlow(GURL(kSearchOrigin), /*sign_in=*/false);
    base::test::TestFuture<MojoResult> result = StartManualAuthAndWaitForDialog(
        search_remote, gaia, "searchok.example", "task_search_ok",
        /*default_save_to_gpm=*/true);
    ASSERT_NE(last_manual_entry_dialog_controller_, nullptr);
    EXPECT_CALL(*mock_sharing_service_, SharePassword)
        .WillOnce(base::test::RunOnceCallback<1>(true));
    last_manual_entry_dialog_controller_->Submit(u"bob", u"pw123",
                                                 /*save_to_gpm=*/true);
    EXPECT_EQ(result.Get(), MojoResult::kSuccess);
    histograms.ExpectUniqueSample(kManualAuthResultHistogram,
                                  UmaResult::kSuccess, 1);
    histograms.ExpectUniqueSample(kManualAuthSearchResultHistogram,
                                  UmaResult::kSuccess, 1);
    histograms.ExpectTotalCount(kManualAuthGeminiResultHistogram, 0);
  }

  saving_histograms.ExpectTotalCount(
      "PasswordManager.RemoteActorCredentialSaving.Result", 0);
}

TEST_F(RemoteActorCredentialSharingImplTest,
       ManualAuthentication_SaveDefaultPrefControlsInitialToggle) {
  base::test::ScopedFeatureList enable_manual_auth(
      features::kRemoteActorManualAuthentication);
  using Result = chrome::mojom::RequestAgentAuthenticationResult;

  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow();
  const std::string gaia = account_info_.GetGaiaId().ToString();

  EXPECT_EQ(profile()->GetPrefs()->GetInteger(
                prefs::kRemoteActorManualAuthSaveToGpmDefault),
            3);

  struct Case {
    int pref_value;
    bool caller_default;
    bool expected_toggle;
  };
  for (const Case& c : std::to_array<Case>({
           {3, true, true},
           {1, true, true},
           {5, true, true},
           {0, true, false},
           {-1, true, false},
           {3, false, false},
       })) {
    profile()->GetPrefs()->SetInteger(
        prefs::kRemoteActorManualAuthSaveToGpmDefault, c.pref_value);
    base::test::TestFuture<Result> result =
        StartManualAuthAndWaitForDialog(remote, gaia, "prefdefault.example",
                                        "task_pref_default", c.caller_default);
    ASSERT_NE(last_manual_entry_dialog_controller_, nullptr);
    EXPECT_EQ(last_manual_entry_dialog_controller_->default_save_to_gpm(),
              c.expected_toggle);
    last_manual_entry_dialog_controller_->Cancel();
    EXPECT_EQ(result.Get(), Result::kCancelled);
  }
}

TEST_F(RemoteActorCredentialSharingImplTest,
       ManualAuthentication_SaveDefaultPrefDecrementsAndResets) {
  base::test::ScopedFeatureList enable_manual_auth(
      features::kRemoteActorManualAuthentication);
  using Result = chrome::mojom::RequestAgentAuthenticationResult;

  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow();
  const std::string gaia = account_info_.GetGaiaId().ToString();
  PrefService* prefs = profile()->GetPrefs();
  auto submit_and_expect = [&](bool caller_default, bool submit_save,
                               bool share_ok, std::optional<bool> expected_init,
                               Result expected_result) {
    base::test::TestFuture<Result> result = StartManualAuthAndWaitForDialog(
        remote, gaia, "optout.example", "task_optout", caller_default);
    ASSERT_NE(last_manual_entry_dialog_controller_, nullptr);
    EXPECT_EQ(last_manual_entry_dialog_controller_->default_save_to_gpm(),
              expected_init);
    EXPECT_CALL(*mock_sharing_service_, SharePassword)
        .WillOnce(base::test::RunOnceCallback<1>(share_ok));
    last_manual_entry_dialog_controller_->Submit(u"alice", u"pw123",
                                                 submit_save);
    EXPECT_EQ(result.Get(), expected_result);
  };

  // Hidden toggle, caller default OFF (or omitted), and failed uploads do not
  // write the pref.
  EXPECT_FALSE(
      prefs->HasPrefPath(prefs::kRemoteActorManualAuthSaveToGpmDefault));
  prefs->SetBoolean(prefs::kCredentialsEnableService, false);
  submit_and_expect(/*caller_default=*/true, /*submit_save=*/false,
                    /*share_ok=*/true, std::nullopt, Result::kSuccess);
  prefs->SetBoolean(prefs::kCredentialsEnableService, true);
  submit_and_expect(/*caller_default=*/false, /*submit_save=*/false,
                    /*share_ok=*/true, false, Result::kSuccess);
  submit_and_expect(/*caller_default=*/false, /*submit_save=*/true,
                    /*share_ok=*/true, false, Result::kSuccess);
  submit_and_expect(/*caller_default=*/true, /*submit_save=*/false,
                    /*share_ok=*/false, true, Result::kUploadFailed);
  EXPECT_FALSE(
      prefs->HasPrefPath(prefs::kRemoteActorManualAuthSaveToGpmDefault));
  EXPECT_EQ(prefs->GetInteger(prefs::kRemoteActorManualAuthSaveToGpmDefault),
            3);

  // Three consecutive opt-outs decrement 3 -> 2 -> 1 -> 0.
  for (int expected_after : {2, 1, 0}) {
    submit_and_expect(/*caller_default=*/true, /*submit_save=*/false,
                      /*share_ok=*/true, true, Result::kSuccess);
    EXPECT_EQ(prefs->GetInteger(prefs::kRemoteActorManualAuthSaveToGpmDefault),
              expected_after);
  }

  // At 0, the toggle defaults OFF (and submitting OFF stays at 0).
  submit_and_expect(/*caller_default=*/true, /*submit_save=*/false,
                    /*share_ok=*/true, false, Result::kSuccess);
  EXPECT_EQ(prefs->GetInteger(prefs::kRemoteActorManualAuthSaveToGpmDefault),
            0);

  // Submitting ON when caller_default is false (or omitted) does not reset.
  submit_and_expect(/*caller_default=*/false, /*submit_save=*/true,
                    /*share_ok=*/true, false, Result::kSuccess);
  EXPECT_EQ(prefs->GetInteger(prefs::kRemoteActorManualAuthSaveToGpmDefault),
            0);

  // Failed opt-in does not reset; successful opt-in with caller_default=true
  // resets 0 -> 3.
  submit_and_expect(/*caller_default=*/true, /*submit_save=*/true,
                    /*share_ok=*/false, false, Result::kUploadFailed);
  EXPECT_EQ(prefs->GetInteger(prefs::kRemoteActorManualAuthSaveToGpmDefault),
            0);
  submit_and_expect(/*caller_default=*/true, /*submit_save=*/true,
                    /*share_ok=*/true, false, Result::kSuccess);
  EXPECT_TRUE(
      prefs->HasPrefPath(prefs::kRemoteActorManualAuthSaveToGpmDefault));
  EXPECT_EQ(prefs->GetInteger(prefs::kRemoteActorManualAuthSaveToGpmDefault),
            3);
}

// Uses `MOCK_TIME` so Blink's 5-second transient user activation lifespan does
// not expire mid-test under slow/ASan runs.
class RemoteActorCredentialSharingImplMockTimeTest
    : public RemoteActorCredentialSharingImplTest {
 public:
  RemoteActorCredentialSharingImplMockTimeTest()
      : RemoteActorCredentialSharingImplTest(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}
};

TEST_F(RemoteActorCredentialSharingImplMockTimeTest,
       SearchSubframe_ChecksActivationChainsAndHonorsAlreadyConsented) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/
      {features::kRemoteActorCredentialSharingSearch,
       features::kRemoteActorCredentialSharingSearchIframe,
       features::kRemoteActorCredentialSharingOriginIsolation,
       features::kRemoteActorCredentialSharingAlreadyConsented,
       features::kRemoteActorManualAuthenticationSearch},
      /*disabled_features=*/
      {features::kRemoteActorCredentialSharingRequireUserActivation});
  SignIn("user@gmail.com");
  AddProfileLogin();

  RecreateWebContentsWithIsolatedSearchAndNavigate(GURL(kGoogleOrigin));
  content::RenderFrameHost* subframe =
      CreateSubframe(main_rfh(), "search_iframe", GURL(kSearchOrigin));
  ASSERT_NE(subframe, nullptr);
  ASSERT_NE(subframe->GetSiteInstance(), main_rfh()->GetSiteInstance());
  ASSERT_TRUE(subframe->GetSiteInstance()->RequiresDedicatedProcess());
  ASSERT_EQ(subframe->GetSiteInstance()->GetSecurityPrincipal().GetHost(),
            "search.google.com");

  // Production `BindReceiver()` binds an allowed Search subframe.
  {
    mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing>
        prod_remote;
    RemoteActorCredentialSharingImpl::BindReceiver(
        prod_remote.BindNewEndpointAndPassDedicatedReceiver(), subframe);
    prod_remote.FlushForTesting();
    EXPECT_TRUE(prod_remote.is_connected());
    EXPECT_NE(RemoteActorCredentialSharingImpl::GetForCurrentDocument(subframe),
              nullptr);
  }

  // Create a second allowed Search subframe bound with the test dialog factory.
  content::RenderFrameHost* subframe_with_dialog =
      CreateSubframe(main_rfh(), "search_iframe_dialog", GURL(kSearchOrigin));
  ASSERT_NE(subframe_with_dialog, nullptr);
  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      BindForFrame(subframe_with_dialog);

  base::HistogramTester histograms;
  SimulateTransientUserActivation(subframe_with_dialog);

  // When `kRemoteActorCredentialSharingAlreadyConsented` is enabled, a
  // subframe honors `user_has_already_consented = true` for a single match
  // (skipping the dialog) while still checking transient user activation
  // without consuming it.
  {
    base::test::TestFuture<chrome::mojom::RequestAgentAuthenticationResult>
        result;
    auto options = chrome::mojom::RequestAgentAuthenticationOptions::New();
    options->user_has_already_consented = true;
    EXPECT_CALL(*mock_sharing_service_, SharePassword)
        .WillOnce(base::test::RunOnceCallback<1>(true));
    remote->RequestAgentAuthentication(
        account_info_.GetGaiaId().ToString(), "example.com", "search_task_1",
        std::move(options), result.GetCallback());
    EXPECT_EQ(result.Get(),
              chrome::mojom::RequestAgentAuthenticationResult::kSuccess);
    EXPECT_EQ(dialog_shown_count_, 0);
    EXPECT_TRUE(subframe_with_dialog->HasTransientUserActivation());
  }

  histograms.ExpectUniqueSample(
      kResultHistogram, RemoteActorCredentialSharingResult::kSuccess, 1);
  histograms.ExpectUniqueSample(
      kSearchResultHistogram, RemoteActorCredentialSharingResult::kSuccess, 1);

  // Because `RequestAgentAuthentication()` did not consume transient user
  // activation, chaining `RequestAgentManualAuthentication()` on the same click
  // succeeds and consumes the activation.
  base::test::TestFuture<chrome::mojom::RequestAgentAuthenticationResult>
      manual_result = StartManualAuthAndWaitForDialog(
          remote, account_info_.GetGaiaId().ToString(), "example.com",
          "search_manual_chain", /*default_save_to_gpm=*/false,
          /*simulate_user_activation=*/false, subframe_with_dialog);
  EXPECT_FALSE(subframe_with_dialog->HasTransientUserActivation());
  ASSERT_NE(last_manual_entry_dialog_controller_, nullptr);
  last_manual_entry_dialog_controller_->Cancel();
  EXPECT_EQ(manual_result.Get(),
            chrome::mojom::RequestAgentAuthenticationResult::kCancelled);

  // Once activation is consumed, a subsequent `RequestAgentAuthentication()`
  // without a fresh click fails even with `AlreadyConsented` enabled and
  // `RequireUserActivation` off.
  base::test::TestFuture<chrome::mojom::RequestAgentAuthenticationResult>
      second_result;
  auto options = chrome::mojom::RequestAgentAuthenticationOptions::New();
  options->user_has_already_consented = true;
  remote->RequestAgentAuthentication(
      account_info_.GetGaiaId().ToString(), "example.com", "search_task_2",
      std::move(options), second_result.GetCallback());
  EXPECT_EQ(second_result.Get(),
            chrome::mojom::RequestAgentAuthenticationResult::kFailed);
  histograms.ExpectTotalCount(kSearchResultHistogram, 1);
}

TEST_F(RemoteActorCredentialSharingImplMockTimeTest,
       SearchSubframe_AlreadyConsentedDisabledShowsDialog) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/
      {features::kRemoteActorCredentialSharingSearch,
       features::kRemoteActorCredentialSharingSearchIframe,
       features::kRemoteActorCredentialSharingOriginIsolation},
      /*disabled_features=*/
      {features::kRemoteActorCredentialSharingAlreadyConsented,
       features::kRemoteActorCredentialSharingRequireUserActivation});
  SignIn("user@gmail.com");
  AddProfileLogin();

  RecreateWebContentsWithIsolatedSearchAndNavigate(GURL(kGoogleOrigin));
  content::RenderFrameHost* subframe =
      CreateSubframe(main_rfh(), "search_iframe", GURL(kSearchOrigin));
  ASSERT_NE(subframe, nullptr);
  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      BindForFrame(subframe);

  base::HistogramTester histograms;
  SimulateTransientUserActivation(subframe);
  base::test::TestFuture<chrome::mojom::RequestAgentAuthenticationResult>
      result;
  base::test::TestFuture<void> dialog_shown_future;
  dialog_shown_quit_closure_ = dialog_shown_future.GetCallback();
  auto options = chrome::mojom::RequestAgentAuthenticationOptions::New();
  options->user_has_already_consented = true;
  remote->RequestAgentAuthentication(account_info_.GetGaiaId().ToString(),
                                     "example.com", "search_task_disabled",
                                     std::move(options), result.GetCallback());
  EXPECT_TRUE(dialog_shown_future.Wait());
  EXPECT_EQ(dialog_shown_count_, 1);
  EXPECT_TRUE(subframe->HasTransientUserActivation());
  ASSERT_EQ(last_dialog_credentials_.size(), 1u);

  EXPECT_CALL(*mock_sharing_service_, SharePassword)
      .WillOnce(base::test::RunOnceCallback<1>(true));
  SimulateDialogSelection(*last_dialog_credentials_[0]);
  EXPECT_EQ(result.Get(),
            chrome::mojom::RequestAgentAuthenticationResult::kSuccess);
  histograms.ExpectUniqueSample(
      kResultHistogram, RemoteActorCredentialSharingResult::kSuccess, 1);
  histograms.ExpectUniqueSample(
      kSearchResultHistogram, RemoteActorCredentialSharingResult::kSuccess, 1);
}

TEST_F(RemoteActorCredentialSharingImplTest,
       SearchSubframe_RequiresSubframeTransientActivationEvenWhenFlagDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/
      {features::kRemoteActorCredentialSharingSearch,
       features::kRemoteActorCredentialSharingSearchIframe,
       features::kRemoteActorCredentialSharingOriginIsolation},
      /*disabled_features=*/
      {features::kRemoteActorCredentialSharingRequireUserActivation});
  SignIn("user@gmail.com");
  AddProfileLogin();

  RecreateWebContentsWithIsolatedSearchAndNavigate(GURL(kGoogleOrigin));
  content::RenderFrameHost* subframe =
      CreateSubframe(main_rfh(), "search_iframe", GURL(kSearchOrigin));
  ASSERT_NE(subframe, nullptr);
  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      BindForFrame(subframe);

  base::HistogramTester histograms;

  // Without any activation, subframe call fails closed before reaching the
  // sharing flow.
  {
    base::test::TestFuture<chrome::mojom::RequestAgentAuthenticationResult>
        result;
    remote->RequestAgentAuthentication(
        account_info_.GetGaiaId().ToString(), "example.com", "task_no_gesture",
        chrome::mojom::RequestAgentAuthenticationOptions::New(),
        result.GetCallback());
    EXPECT_EQ(result.Get(),
              chrome::mojom::RequestAgentAuthenticationResult::kFailed);
  }

  // Activation on the parent `www.google.com` frame does not satisfy the
  // subframe's activation requirement.
  {
    SimulateTransientUserActivation(main_rfh());
    EXPECT_FALSE(subframe->HasTransientUserActivation());
    base::test::TestFuture<chrome::mojom::RequestAgentAuthenticationResult>
        result;
    remote->RequestAgentAuthentication(
        account_info_.GetGaiaId().ToString(), "example.com",
        "task_parent_gesture",
        chrome::mojom::RequestAgentAuthenticationOptions::New(),
        result.GetCallback());
    EXPECT_EQ(result.Get(),
              chrome::mojom::RequestAgentAuthenticationResult::kFailed);
  }

  histograms.ExpectTotalCount(kResultHistogram, 0);
  histograms.ExpectTotalCount(kSearchResultHistogram, 0);
  EXPECT_EQ(dialog_shown_count_, 0);
}

TEST_F(RemoteActorCredentialSharingImplTest,
       SearchSubframe_RejectsHiddenWebContents) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/
      {features::kRemoteActorCredentialSharingSearch,
       features::kRemoteActorCredentialSharingSearchIframe,
       features::kRemoteActorCredentialSharingOriginIsolation},
      /*disabled_features=*/{});
  SignIn("user@gmail.com");
  AddProfileLogin();

  RecreateWebContentsWithIsolatedSearchAndNavigate(GURL(kGoogleOrigin));
  content::RenderFrameHost* subframe =
      CreateSubframe(main_rfh(), "search_iframe", GURL(kSearchOrigin));
  ASSERT_NE(subframe, nullptr);
  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      BindForFrame(subframe);

  // 1. WebContents already hidden at request time -> returns false without
  //    showing a dialog or consuming transient activation.
  web_contents()->WasHidden();
  SimulateTransientUserActivation(subframe);
  {
    base::test::TestFuture<chrome::mojom::RequestAgentAuthenticationResult>
        result;
    remote->RequestAgentAuthentication(
        account_info_.GetGaiaId().ToString(), "example.com", "task_hidden_1",
        chrome::mojom::RequestAgentAuthenticationOptions::New(),
        result.GetCallback());
    EXPECT_EQ(result.Get(),
              chrome::mojom::RequestAgentAuthenticationResult::kFailed);
    EXPECT_TRUE(subframe->HasTransientUserActivation());
    EXPECT_EQ(dialog_shown_count_, 0);
  }

  // 2. WebContents hidden asynchronously before `ShowCredentialSelection()` ->
  //    aborts without showing a dialog.
  web_contents()->WasShown();
  SimulateTransientUserActivation(subframe);
  {
    RemoteActorCredentialSharingImpl* impl =
        RemoteActorCredentialSharingImpl::GetForCurrentDocument(subframe);
    ASSERT_NE(impl, nullptr);
    base::HistogramTester histograms;
    base::test::TestFuture<chrome::mojom::RequestAgentAuthenticationResult>
        result;
    impl->RequestAgentAuthentication(
        account_info_.GetGaiaId().ToString(), "example.com", "task_hidden_2",
        chrome::mojom::RequestAgentAuthenticationOptions::New(),
        result.GetCallback());
    web_contents()->WasHidden();
    EXPECT_EQ(result.Get(),
              chrome::mojom::RequestAgentAuthenticationResult::kFailed);
    EXPECT_EQ(dialog_shown_count_, 0);
    histograms.ExpectUniqueSample(
        kSearchResultHistogram, RemoteActorCredentialSharingResult::kOtherError,
        1);
  }
}

TEST_F(RemoteActorCredentialSharingImplTest,
       SearchSubframe_TabLevelConcurrencyBlocksSecondIframe) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/
      {features::kRemoteActorCredentialSharingSearch,
       features::kRemoteActorCredentialSharingSearchIframe,
       features::kRemoteActorCredentialSharingOriginIsolation},
      /*disabled_features=*/{});
  SignIn("user@gmail.com");
  AddProfileLogin();

  RecreateWebContentsWithIsolatedSearchAndNavigate(GURL(kGoogleOrigin));
  content::RenderFrameHost* subframe_1 =
      CreateSubframe(main_rfh(), "search_iframe_1", GURL(kSearchOrigin));
  content::RenderFrameHost* subframe_2 =
      CreateSubframe(main_rfh(), "search_iframe_2", GURL(kSearchOrigin));
  ASSERT_NE(subframe_1, nullptr);
  ASSERT_NE(subframe_2, nullptr);

  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote_1 =
      BindForFrame(subframe_1);
  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote_2 =
      BindForFrame(subframe_2);

  // Open dialog from subframe_1.
  SimulateTransientUserActivation(subframe_1);
  base::test::TestFuture<chrome::mojom::RequestAgentAuthenticationResult>
      first_result;
  base::test::TestFuture<void> dialog_shown_future;
  dialog_shown_quit_closure_ = dialog_shown_future.GetCallback();
  remote_1->RequestAgentAuthentication(
      account_info_.GetGaiaId().ToString(), "example.com", "task_iframe_1",
      chrome::mojom::RequestAgentAuthenticationOptions::New(),
      first_result.GetCallback());
  EXPECT_TRUE(dialog_shown_future.Wait());
  ASSERT_NE(last_dialog_controller_, nullptr);

  // Concurrent request from subframe_2 is blocked at the WebContents level.
  {
    base::HistogramTester histograms;
    SimulateTransientUserActivation(subframe_2);
    base::test::TestFuture<chrome::mojom::RequestAgentAuthenticationResult>
        second_result;
    remote_2->RequestAgentAuthentication(
        account_info_.GetGaiaId().ToString(), "example.com", "task_iframe_2",
        chrome::mojom::RequestAgentAuthenticationOptions::New(),
        second_result.GetCallback());
    EXPECT_EQ(second_result.Get(),
              chrome::mojom::RequestAgentAuthenticationResult::kFailed);
    histograms.ExpectUniqueSample(
        kSearchResultHistogram,
        RemoteActorCredentialSharingResult::kRequestAlreadyInProgress, 1);
  }

  // Cancel subframe_1 dialog, then verify subframe_2 can proceed.
  SimulateDialogSelection(std::nullopt);
  EXPECT_EQ(first_result.Get(),
            chrome::mojom::RequestAgentAuthenticationResult::kFailed);

  SimulateTransientUserActivation(subframe_2);
  base::test::TestFuture<chrome::mojom::RequestAgentAuthenticationResult>
      third_result;
  base::test::TestFuture<void> second_dialog_future;
  dialog_shown_quit_closure_ = second_dialog_future.GetCallback();
  remote_2->RequestAgentAuthentication(
      account_info_.GetGaiaId().ToString(), "example.com", "task_iframe_3",
      chrome::mojom::RequestAgentAuthenticationOptions::New(),
      third_result.GetCallback());
  EXPECT_TRUE(second_dialog_future.Wait());
  SimulateDialogSelection(std::nullopt);
  EXPECT_EQ(third_result.Get(),
            chrome::mojom::RequestAgentAuthenticationResult::kFailed);
}

TEST_F(RemoteActorCredentialSharingImplTest,
       SearchSubframe_RejectsDisallowedContextsAndKillSwitches) {
  auto verify_subframe_rejected = [&](content::RenderFrameHost* subframe) {
    ASSERT_NE(subframe, nullptr);
    // `BindReceiver()` silently drops disallowed subframes.
    mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing>
        bind_remote;
    RemoteActorCredentialSharingImpl::BindReceiver(
        bind_remote.BindNewEndpointAndPassDedicatedReceiver(), subframe);
    bind_remote.FlushForTesting();
    EXPECT_FALSE(bind_remote.is_connected());
    EXPECT_EQ(RemoteActorCredentialSharingImpl::GetForCurrentDocument(subframe),
              nullptr);

    // Direct `RequestAgentAuthentication()` triggers a bad message.
    mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
        BindForFrame(subframe);
    SimulateTransientUserActivation(subframe);
    MockBadMessageHelper bad_message_helper;
    base::test::TestFuture<std::string> bad_message_future;
    EXPECT_CALL(bad_message_helper, OnBadMessage)
        .WillOnce([&bad_message_future](const std::string& error) {
          bad_message_future.SetValue(error);
        });
    remote->RequestAgentAuthentication(
        "123456789", "example.com", "task_1",
        chrome::mojom::RequestAgentAuthenticationOptions::New(),
        base::DoNothing());
    EXPECT_THAT(bad_message_future.Get(),
                testing::HasSubstr(
                    "RemoteActorCredentialSharing: Request from subframe"));
  };

  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures(
        /*enabled_features=*/
        {features::kRemoteActorCredentialSharingSearch,
         features::kRemoteActorCredentialSharingSearchIframe,
         features::kRemoteActorCredentialSharingOriginIsolation},
        /*disabled_features=*/{});

    // 1. Wrong embedder origin (`https://evil.example`).
    {
      SCOPED_TRACE("wrong embedder");
      RecreateWebContentsWithIsolatedSearchAndNavigate(
          GURL("https://evil.example"));
      verify_subframe_rejected(
          CreateSubframe(main_rfh(), "search_iframe", GURL(kSearchOrigin)));
    }

    // 2. Non-www Google embedder (`https://google.com`).
    {
      SCOPED_TRACE("apex google.com embedder");
      RecreateWebContentsWithIsolatedSearchAndNavigate(
          GURL("https://google.com"));
      verify_subframe_rejected(
          CreateSubframe(main_rfh(), "search_iframe", GURL(kSearchOrigin)));
    }

    // 3. Nested grandchild iframe (`www.google.com -> www.google.com ->
    //    search.google.com`).
    {
      SCOPED_TRACE("nested grandchild iframe");
      RecreateWebContentsWithIsolatedSearchAndNavigate(GURL(kGoogleOrigin));
      content::RenderFrameHost* middle =
          CreateSubframe(main_rfh(), "middle", GURL(kGoogleOrigin));
      ASSERT_NE(middle, nullptr);
      verify_subframe_rejected(
          CreateSubframe(middle, "grandchild", GURL(kSearchOrigin)));
    }

    // 4. Isolated Gemini iframe inside `www.google.com` (distinct SiteInstance,
    //    uniquely pinning the `RemoteActorType::kSearch` check).
    {
      SCOPED_TRACE("gemini iframe");
      content::ChildProcessSecurityPolicy::GetInstance()
          ->AddFutureIsolatedOrigins(
              {url::Origin::Create(GURL(kGeminiOrigin))},
              content::ChildProcessSecurityPolicy::IsolatedOriginSource::TEST,
              profile());
      RecreateWebContentsWithIsolatedSearchAndNavigate(GURL(kGoogleOrigin));
      content::RenderFrameHost* gemini_subframe =
          CreateSubframe(main_rfh(), "gemini_iframe", GURL(kGeminiOrigin));
      ASSERT_NE(gemini_subframe, nullptr);
      ASSERT_NE(gemini_subframe->GetSiteInstance(),
                main_rfh()->GetSiteInstance());
      verify_subframe_rejected(gemini_subframe);
    }

    // 5. Sandboxed opaque `search.google.com` iframe.
    {
      SCOPED_TRACE("sandboxed opaque iframe");
      RecreateWebContentsWithIsolatedSearchAndNavigate(GURL(kGoogleOrigin));
      content::RenderFrameHost* opaque_subframe =
          CreateSubframe(main_rfh(), "opaque_iframe", GURL(kSearchOrigin),
                         /*sandbox_opaque=*/true);
      ASSERT_NE(opaque_subframe, nullptr);
      ASSERT_TRUE(opaque_subframe->GetLastCommittedOrigin().opaque());
      verify_subframe_rejected(opaque_subframe);
    }
  }

  // 6. Non-isolated `search.google.com` iframe:
  //    (a) sharing eTLD+1 SiteInstance with `www.google.com`;
  //    (b) distinct SiteInstance (when only `www.google.com` is isolated),
  //        specifically exercising the `GetHost() == origin.host()` check.
  {
    SCOPED_TRACE("non-isolated process");
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures(
        /*enabled_features=*/
        {features::kRemoteActorCredentialSharingSearch,
         features::kRemoteActorCredentialSharingSearchIframe,
         features::kRemoteActorCredentialSharingOriginIsolation},
        /*disabled_features=*/{::features::kOriginKeyedProcessesByDefault});
    // (a) Fresh profile without `AddFutureIsolatedOrigins` so
    // `search.google.com` shares the `https://google.com` SiteInstance.
    {
      SCOPED_TRACE("shared eTLD+1 SiteInstance");
      std::unique_ptr<TestingProfile> unisolated_profile =
          std::make_unique<TestingProfile>();
      std::unique_ptr<content::WebContents> contents =
          content::WebContentsTester::CreateTestWebContents(
              unisolated_profile.get(), nullptr);
      content::NavigationSimulator::NavigateAndCommitFromBrowser(
          contents.get(), GURL(kGoogleOrigin));
      content::RenderFrameHost* parent = contents->GetPrimaryMainFrame();
      parent->GetProcess()->Init();
      content::RenderFrameHostTester::For(parent)
          ->InitializeRenderFrameIfNeeded();
      content::RenderFrameHost* unisolated_subframe =
          CreateSubframe(parent, "unisolated_search", GURL(kSearchOrigin));
      ASSERT_NE(unisolated_subframe, nullptr);
      ASSERT_EQ(unisolated_subframe->GetSiteInstance(),
                parent->GetSiteInstance());
      verify_subframe_rejected(unisolated_subframe);
    }

    // (b) Isolate only `www.google.com` so `search.google.com` lands in a
    // distinct site-keyed `google.com` SiteInstance (`GetHost() !=
    // "search.google.com"`).
    {
      SCOPED_TRACE("distinct site-keyed SiteInstance");
      std::unique_ptr<TestingProfile> google_only_isolated_profile =
          std::make_unique<TestingProfile>();
      content::ChildProcessSecurityPolicy::GetInstance()
          ->AddFutureIsolatedOrigins(
              {url::Origin::Create(GURL(kGoogleOrigin))},
              content::ChildProcessSecurityPolicy::IsolatedOriginSource::TEST,
              google_only_isolated_profile.get());
      std::unique_ptr<content::WebContents> contents =
          content::WebContentsTester::CreateTestWebContents(
              google_only_isolated_profile.get(), nullptr);
      content::NavigationSimulator::NavigateAndCommitFromBrowser(
          contents.get(), GURL(kGoogleOrigin));
      content::RenderFrameHost* parent = contents->GetPrimaryMainFrame();
      parent->GetProcess()->Init();
      content::RenderFrameHostTester::For(parent)
          ->InitializeRenderFrameIfNeeded();
      content::RenderFrameHost* site_keyed_subframe =
          CreateSubframe(parent, "site_keyed_search", GURL(kSearchOrigin));
      ASSERT_NE(site_keyed_subframe, nullptr);
      ASSERT_NE(site_keyed_subframe->GetSiteInstance(),
                parent->GetSiteInstance());
      ASSERT_TRUE(
          site_keyed_subframe->GetSiteInstance()->RequiresDedicatedProcess());
      ASSERT_EQ(site_keyed_subframe->GetSiteInstance()
                    ->GetSecurityPrincipal()
                    .GetHost(),
                "google.com");
      verify_subframe_rejected(site_keyed_subframe);
    }
  }

  // 7. Kill switches disabled (`SearchIframe`, `OriginIsolation`, `Search`).
  for (const base::Feature* disabled_feature : {
           &features::kRemoteActorCredentialSharingSearchIframe,
           &features::kRemoteActorCredentialSharingOriginIsolation,
           &features::kRemoteActorCredentialSharingSearch,
       }) {
    SCOPED_TRACE(disabled_feature->name);
    base::test::ScopedFeatureList feature_list;
    std::vector<base::test::FeatureRef> enabled = {
        features::kRemoteActorCredentialSharingSearch,
        features::kRemoteActorCredentialSharingSearchIframe,
        features::kRemoteActorCredentialSharingOriginIsolation,
    };
    std::erase_if(enabled, [disabled_feature](const base::test::FeatureRef& f) {
      return &*f == disabled_feature;
    });
    feature_list.InitWithFeatures(enabled, {*disabled_feature});

    RecreateWebContentsWithIsolatedSearchAndNavigate(GURL(kGoogleOrigin));
    verify_subframe_rejected(
        CreateSubframe(main_rfh(), "search_iframe", GURL(kSearchOrigin)));
  }
}

TEST_F(RemoteActorCredentialSharingImplTest,
       SearchSubframe_PendingDeletionReturnsFalseWithoutBadMessage) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/
      {features::kRemoteActorCredentialSharingSearch,
       features::kRemoteActorCredentialSharingSearchIframe,
       features::kRemoteActorCredentialSharingOriginIsolation},
      /*disabled_features=*/{});

  RecreateWebContentsWithIsolatedSearchAndNavigate(GURL(kGoogleOrigin));
  content::RenderFrameHost* subframe =
      CreateSubframe(main_rfh(), "search_iframe", GURL(kSearchOrigin));
  ASSERT_NE(subframe, nullptr);
  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      BindForFrame(subframe);

  content::LeaveInPendingDeletionState(subframe);
  content::NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("https://example.com"), subframe);
  ASSERT_EQ(subframe->GetLifecycleState(),
            content::RenderFrameHost::LifecycleState::kPendingDeletion);

  MockBadMessageHelper bad_message_helper;
  EXPECT_CALL(bad_message_helper, OnBadMessage).Times(0);

  base::test::TestFuture<chrome::mojom::RequestAgentAuthenticationResult>
      result;
  remote->RequestAgentAuthentication(
      "123456789", "example.com", "task_pending_delete",
      chrome::mojom::RequestAgentAuthenticationOptions::New(),
      result.GetCallback());
  EXPECT_EQ(result.Get(),
            chrome::mojom::RequestAgentAuthenticationResult::kFailed);
}

TEST_F(RemoteActorCredentialSharingImplTest,
       SearchSubframe_NavigationDuringGetLoginsOrDialogAbortsFlow) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/
      {features::kRemoteActorCredentialSharingSearch,
       features::kRemoteActorCredentialSharingSearchIframe,
       features::kRemoteActorCredentialSharingOriginIsolation},
      /*disabled_features=*/{});
  SignIn("user@gmail.com");
  AddProfileLogin();

  // 1. Navigating the subframe away during async `GetLogins()` (leaving it in
  //    pending deletion while the primary page stays active) must abort before
  //    `ShowCredentialSelection()` without showing a dialog.
  {
    RecreateWebContentsWithIsolatedSearchAndNavigate(GURL(kGoogleOrigin));
    content::RenderFrameHost* subframe =
        CreateSubframe(main_rfh(), "search_iframe_1", GURL(kSearchOrigin));
    ASSERT_NE(subframe, nullptr);
    mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
        BindForFrame(subframe);
    RemoteActorCredentialSharingImpl* impl =
        RemoteActorCredentialSharingImpl::GetForCurrentDocument(subframe);
    ASSERT_NE(impl, nullptr);

    SimulateTransientUserActivation(subframe);
    base::HistogramTester histograms;
    base::test::TestFuture<chrome::mojom::RequestAgentAuthenticationResult>
        result;
    impl->RequestAgentAuthentication(
        account_info_.GetGaiaId().ToString(), "example.com", "task_nav_pre",
        chrome::mojom::RequestAgentAuthenticationOptions::New(),
        result.GetCallback());
    content::LeaveInPendingDeletionState(subframe);
    content::NavigationSimulator::NavigateAndCommitFromDocument(
        GURL("https://example.com"), subframe);
    ASSERT_EQ(subframe->GetLifecycleState(),
              content::RenderFrameHost::LifecycleState::kPendingDeletion);

    EXPECT_EQ(result.Get(),
              chrome::mojom::RequestAgentAuthenticationResult::kFailed);
    EXPECT_EQ(dialog_shown_count_, 0);
    histograms.ExpectUniqueSample(
        kSearchResultHistogram, RemoteActorCredentialSharingResult::kOtherError,
        1);
  }

  // 2. Navigating the subframe away while the credential selection dialog is
  //    open must abort in `OnDialogResult()` without calling `SharePassword()`.
  {
    RecreateWebContentsWithIsolatedSearchAndNavigate(GURL(kGoogleOrigin));
    content::RenderFrameHost* subframe =
        CreateSubframe(main_rfh(), "search_iframe_2", GURL(kSearchOrigin));
    ASSERT_NE(subframe, nullptr);
    mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
        BindForFrame(subframe);

    SimulateTransientUserActivation(subframe);
    base::HistogramTester histograms;
    base::test::TestFuture<chrome::mojom::RequestAgentAuthenticationResult>
        result;
    base::test::TestFuture<void> dialog_shown_future;
    dialog_shown_quit_closure_ = dialog_shown_future.GetCallback();
    remote->RequestAgentAuthentication(
        account_info_.GetGaiaId().ToString(), "example.com", "task_nav_mid",
        chrome::mojom::RequestAgentAuthenticationOptions::New(),
        result.GetCallback());
    EXPECT_TRUE(dialog_shown_future.Wait());
    ASSERT_EQ(last_dialog_credentials_.size(), 1u);

    content::LeaveInPendingDeletionState(subframe);
    content::NavigationSimulator::NavigateAndCommitFromDocument(
        GURL("https://example.com"), subframe);
    ASSERT_EQ(subframe->GetLifecycleState(),
              content::RenderFrameHost::LifecycleState::kPendingDeletion);

    EXPECT_CALL(*mock_sharing_service_, SharePassword).Times(0);
    SimulateDialogSelection(*last_dialog_credentials_[0]);
    EXPECT_EQ(result.Get(),
              chrome::mojom::RequestAgentAuthenticationResult::kFailed);
    histograms.ExpectUniqueSample(
        kSearchResultHistogram, RemoteActorCredentialSharingResult::kOtherError,
        1);
  }

  // 3. Navigating a primary main frame away while the dialog is open (making
  //    the originating frame inactive / non-primary) also aborts in
  //    `OnDialogResult()` without calling `SharePassword()`.
  {
    mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
        SetUpAndBindFlow(GURL(kSearchOrigin), /*sign_in=*/false);
    content::RenderFrameHost* old_main_rfh = main_rfh();
    base::HistogramTester histograms;
    base::test::TestFuture<bool> result =
        StartAuthAndWaitForDialog(remote, "task_main_nav_mid");
    ASSERT_EQ(last_dialog_credentials_.size(), 1u);

    content::LeaveInPendingDeletionState(old_main_rfh);
    NavigateAndCommit(GURL("https://example.com"));
    ASSERT_FALSE(old_main_rfh->IsActive());
    ASSERT_FALSE(old_main_rfh->GetPage().IsPrimary());

    EXPECT_CALL(*mock_sharing_service_, SharePassword).Times(0);
    SimulateDialogSelection(*last_dialog_credentials_[0]);
    EXPECT_FALSE(result.Get());
    histograms.ExpectUniqueSample(
        kSearchResultHistogram, RemoteActorCredentialSharingResult::kOtherError,
        1);
  }
}

TEST_F(RemoteActorCredentialSharingImplTest,
       SearchSubframe_SaveAgentPasswordStaysPrimaryMainFrameOnly) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/
      {features::kRemoteActorCredentialSharingSearch,
       features::kRemoteActorCredentialSharingSearchIframe,
       features::kRemoteActorCredentialSharingOriginIsolation,
       features::kRemoteActorCredentialSharingSaveNewCredential},
      /*disabled_features=*/{});

  RecreateWebContentsWithIsolatedSearchAndNavigate(GURL(kGoogleOrigin));
  content::RenderFrameHost* subframe =
      CreateSubframe(main_rfh(), "search_iframe_save", GURL(kSearchOrigin));
  ASSERT_NE(subframe, nullptr);
  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      BindForFrame(subframe);
  SimulateTransientUserActivation(subframe);

  MockBadMessageHelper bad_message_helper;
  base::test::TestFuture<std::string> bad_message_future;
  EXPECT_CALL(bad_message_helper, OnBadMessage)
      .WillOnce([&bad_message_future](const std::string& error) {
        bad_message_future.SetValue(error);
      });
  remote->SaveAgentPassword(
      chrome::mojom::SaveAgentPasswordOptions::New(
          "123456789", "example.com", u"alice", u"secret123",
          /*save_to_passbox=*/false, /*save_to_gpm=*/true, std::nullopt),
      base::DoNothing());
  EXPECT_THAT(bad_message_future.Get(),
              testing::HasSubstr(
                  "RemoteActorCredentialSharing: Save request from subframe"));
}

TEST_F(
    RemoteActorCredentialSharingImplTest,
    SearchSubframe_ManualAuthentication_AllowedConsumesActivationAndRecordsMetrics) {
  using MojoResult = chrome::mojom::RequestAgentAuthenticationResult;
  using UmaResult = RemoteActorManualAuthenticationResult;

  // Disable `RequireUserActivation` globally to prove Search subframes still
  // strictly require and consume transient user activation.
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/
      {features::kRemoteActorCredentialSharingSearch,
       features::kRemoteActorCredentialSharingSearchIframe,
       features::kRemoteActorCredentialSharingOriginIsolation,
       features::kRemoteActorManualAuthenticationSearch},
      /*disabled_features=*/
      {features::kRemoteActorManualAuthenticationRequireUserActivation});
  SignIn("user@gmail.com");

  RecreateWebContentsWithIsolatedSearchAndNavigate(GURL(kGoogleOrigin));
  content::RenderFrameHost* subframe =
      CreateSubframe(main_rfh(), "search_iframe_manual", GURL(kSearchOrigin));
  ASSERT_NE(subframe, nullptr);
  ASSERT_NE(subframe->GetSiteInstance(), main_rfh()->GetSiteInstance());

  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      BindForFrame(subframe);
  const std::string gaia = account_info_.GetGaiaId().ToString();

  // 1. Without user activation, subframe manual auth fails without logging UMA.
  {
    base::HistogramTester histograms;
    EXPECT_EQ(RequestManualAuth(remote, gaia, "example.com", "task_no_act",
                                /*default_save_to_gpm=*/true,
                                /*simulate_user_activation=*/false, subframe),
              MojoResult::kFailed);
    EXPECT_EQ(manual_entry_dialog_shown_count_, 0);
    histograms.ExpectTotalCount(kManualAuthResultHistogram, 0);
    histograms.ExpectTotalCount(kManualAuthSearchResultHistogram, 0);
  }

  // 2. With transient user activation, subframe manual auth consumes it,
  //    preserves `default_save_to_gpm`, uploads, and records Search UMA.
  {
    base::HistogramTester histograms;
    base::test::TestFuture<MojoResult> result = StartManualAuthAndWaitForDialog(
        remote, gaia, "example.com", "task_subframe_ok",
        /*default_save_to_gpm=*/true, /*simulate_user_activation=*/true,
        subframe);
    EXPECT_FALSE(subframe->HasTransientUserActivation());
    ASSERT_NE(last_manual_entry_dialog_controller_, nullptr);
    EXPECT_EQ(last_manual_entry_dialog_controller_->default_save_to_gpm(),
              std::optional<bool>(true));

    EXPECT_CALL(*mock_sharing_service_, SharePassword)
        .WillOnce(base::test::RunOnceCallback<1>(true));
    last_manual_entry_dialog_controller_->Submit(u"alice", u"pw123",
                                                 /*save_to_gpm=*/true);
    EXPECT_EQ(result.Get(), MojoResult::kSuccess);
    histograms.ExpectUniqueSample(kManualAuthResultHistogram,
                                  UmaResult::kSuccess, 1);
    histograms.ExpectUniqueSample(kManualAuthSearchResultHistogram,
                                  UmaResult::kSuccess, 1);
    histograms.ExpectTotalCount(kManualAuthGeminiResultHistogram, 0);
  }

  // 3. A second call without fresh activation is rejected (not logged).
  {
    base::HistogramTester histograms;
    EXPECT_EQ(RequestManualAuth(remote, gaia, "example.com", "task_second",
                                /*default_save_to_gpm=*/false,
                                /*simulate_user_activation=*/false, subframe),
              MojoResult::kFailed);
    histograms.ExpectTotalCount(kManualAuthResultHistogram, 0);
  }
}

TEST_F(
    RemoteActorCredentialSharingImplTest,
    SearchSubframe_ManualAuthentication_RejectsHiddenInactiveAndConcurrentFlows) {
  using MojoResult = chrome::mojom::RequestAgentAuthenticationResult;
  using UmaResult = RemoteActorManualAuthenticationResult;

  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/
      {features::kRemoteActorCredentialSharingSearch,
       features::kRemoteActorCredentialSharingSearchIframe,
       features::kRemoteActorCredentialSharingOriginIsolation,
       features::kRemoteActorManualAuthenticationSearch},
      /*disabled_features=*/{});
  SignIn("user@gmail.com");
  AddProfileLogin();
  const std::string gaia = account_info_.GetGaiaId().ToString();

  // 1. Hidden WebContents at request time -> kFailed + kOtherError, consumes
  //    activation.
  {
    RecreateWebContentsWithIsolatedSearchAndNavigate(GURL(kGoogleOrigin));
    content::RenderFrameHost* subframe =
        CreateSubframe(main_rfh(), "search_hidden_1", GURL(kSearchOrigin));
    ASSERT_NE(subframe, nullptr);
    mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
        BindForFrame(subframe);
    base::HistogramTester histograms;
    web_contents()->WasHidden();
    EXPECT_EQ(RequestManualAuth(remote, gaia, "example.com", "task_hidden_1",
                                /*default_save_to_gpm=*/false,
                                /*simulate_user_activation=*/true, subframe),
              MojoResult::kFailed);
    EXPECT_FALSE(subframe->HasTransientUserActivation());
    EXPECT_EQ(manual_entry_dialog_shown_count_, 0);
    histograms.ExpectUniqueSample(kManualAuthSearchResultHistogram,
                                  UmaResult::kOtherError, 1);
  }

  // 2. WebContents hidden asynchronously during `NeverSavedChecker` -> aborts
  //    in `OnNeverSavedChecked()` without showing a dialog.
  {
    RecreateWebContentsWithIsolatedSearchAndNavigate(GURL(kGoogleOrigin));
    content::RenderFrameHost* subframe =
        CreateSubframe(main_rfh(), "search_hidden_2", GURL(kSearchOrigin));
    ASSERT_NE(subframe, nullptr);
    mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
        BindForFrame(subframe);
    RemoteActorCredentialSharingImpl* impl =
        RemoteActorCredentialSharingImpl::GetForCurrentDocument(subframe);
    ASSERT_NE(impl, nullptr);
    SimulateTransientUserActivation(subframe);
    base::HistogramTester histograms;
    base::test::TestFuture<MojoResult> result;
    impl->RequestAgentManualAuthentication(
        chrome::mojom::RequestAgentManualAuthenticationOptions::New(
            gaia, "example.com", "task_hidden_2",
            /*default_save_to_gpm=*/true),
        result.GetCallback());
    web_contents()->WasHidden();
    EXPECT_EQ(result.Get(), MojoResult::kFailed);
    EXPECT_EQ(manual_entry_dialog_shown_count_, 0);
    histograms.ExpectUniqueSample(kManualAuthSearchResultHistogram,
                                  UmaResult::kOtherError, 1);
  }

  // 3. Navigating the subframe away during `NeverSavedChecker` aborts in
  //    `OnNeverSavedChecked()` without showing a dialog.
  {
    RecreateWebContentsWithIsolatedSearchAndNavigate(GURL(kGoogleOrigin));
    content::RenderFrameHost* subframe =
        CreateSubframe(main_rfh(), "search_nav_pre", GURL(kSearchOrigin));
    ASSERT_NE(subframe, nullptr);
    mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
        BindForFrame(subframe);
    RemoteActorCredentialSharingImpl* impl =
        RemoteActorCredentialSharingImpl::GetForCurrentDocument(subframe);
    ASSERT_NE(impl, nullptr);
    SimulateTransientUserActivation(subframe);
    base::HistogramTester histograms;
    base::test::TestFuture<MojoResult> result;
    impl->RequestAgentManualAuthentication(
        chrome::mojom::RequestAgentManualAuthenticationOptions::New(
            gaia, "example.com", "task_nav_pre",
            /*default_save_to_gpm=*/true),
        result.GetCallback());
    content::LeaveInPendingDeletionState(subframe);
    content::NavigationSimulator::NavigateAndCommitFromDocument(
        GURL("https://example.com"), subframe);
    ASSERT_EQ(subframe->GetLifecycleState(),
              content::RenderFrameHost::LifecycleState::kPendingDeletion);
    EXPECT_EQ(result.Get(), MojoResult::kFailed);
    EXPECT_EQ(manual_entry_dialog_shown_count_, 0);
    histograms.ExpectUniqueSample(kManualAuthSearchResultHistogram,
                                  UmaResult::kOtherError, 1);
  }

  // 4. Navigating the subframe away while dialog is open aborts on Submit in
  //    `OnDialogResult()` without calling `SharePassword()`, and a pending-
  //    deletion eligible Search subframe rejects without a Mojo bad message.
  {
    RecreateWebContentsWithIsolatedSearchAndNavigate(GURL(kGoogleOrigin));
    content::RenderFrameHost* subframe =
        CreateSubframe(main_rfh(), "search_nav_mid", GURL(kSearchOrigin));
    ASSERT_NE(subframe, nullptr);
    mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
        BindForFrame(subframe);
    base::HistogramTester histograms;
    base::test::TestFuture<MojoResult> result = StartManualAuthAndWaitForDialog(
        remote, gaia, "example.com", "task_nav_mid",
        /*default_save_to_gpm=*/true, /*simulate_user_activation=*/true,
        subframe);
    ASSERT_NE(last_manual_entry_dialog_controller_, nullptr);

    content::LeaveInPendingDeletionState(subframe);
    content::NavigationSimulator::NavigateAndCommitFromDocument(
        GURL("https://example.com"), subframe);
    ASSERT_EQ(subframe->GetLifecycleState(),
              content::RenderFrameHost::LifecycleState::kPendingDeletion);

    EXPECT_CALL(*mock_sharing_service_, SharePassword).Times(0);
    last_manual_entry_dialog_controller_->Submit(u"alice", u"pw123",
                                                 /*save_to_gpm=*/false);
    EXPECT_EQ(result.Get(), MojoResult::kFailed);
    histograms.ExpectUniqueSample(kManualAuthSearchResultHistogram,
                                  UmaResult::kOtherError, 1);

    // Calling again on the pending-deletion eligible subframe returns kFailed
    // gracefully without reporting a Mojo bad message.
    MockBadMessageHelper bad_message_helper;
    EXPECT_CALL(bad_message_helper, OnBadMessage).Times(0);
    EXPECT_EQ(RequestManualAuth(remote, gaia, "example.com", "task_nav_after",
                                /*default_save_to_gpm=*/false,
                                /*simulate_user_activation=*/false, subframe),
              MojoResult::kFailed);
  }

  // 5. Cross-frame concurrency: active sharing flow in subframe_1 blocks
  //    manual auth in subframe_2, and active manual auth in subframe_1 blocks
  //    sharing flow in subframe_2.
  {
    RecreateWebContentsWithIsolatedSearchAndNavigate(GURL(kGoogleOrigin));
    content::RenderFrameHost* subframe_1 =
        CreateSubframe(main_rfh(), "search_conc_1", GURL(kSearchOrigin));
    content::RenderFrameHost* subframe_2 =
        CreateSubframe(main_rfh(), "search_conc_2", GURL(kSearchOrigin));
    ASSERT_NE(subframe_1, nullptr);
    ASSERT_NE(subframe_2, nullptr);
    mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing>
        remote_1 = BindForFrame(subframe_1);
    mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing>
        remote_2 = BindForFrame(subframe_2);

    // Active sharing flow in subframe_1 blocks manual auth in subframe_2.
    SimulateTransientUserActivation(subframe_1);
    base::test::TestFuture<chrome::mojom::RequestAgentAuthenticationResult>
        share_result;
    base::test::TestFuture<void> share_dialog_future;
    dialog_shown_quit_closure_ = share_dialog_future.GetCallback();
    remote_1->RequestAgentAuthentication(
        gaia, "example.com", "task_share_active",
        chrome::mojom::RequestAgentAuthenticationOptions::New(),
        share_result.GetCallback());
    EXPECT_TRUE(share_dialog_future.Wait());
    {
      base::HistogramTester histograms;
      EXPECT_EQ(
          RequestManualAuth(remote_2, gaia, "example.com", "task_m_block",
                            /*default_save_to_gpm=*/false,
                            /*simulate_user_activation=*/true, subframe_2),
          MojoResult::kFailed);
      histograms.ExpectUniqueSample(kManualAuthSearchResultHistogram,
                                    UmaResult::kRequestAlreadyInProgress, 1);
    }
    SimulateDialogSelection(std::nullopt);
    EXPECT_EQ(share_result.Get(),
              chrome::mojom::RequestAgentAuthenticationResult::kFailed);

    // Active manual auth in subframe_1 blocks sharing flow in subframe_2.
    base::test::TestFuture<MojoResult> manual_result =
        StartManualAuthAndWaitForDialog(
            remote_1, gaia, "example.com", "task_manual_active",
            /*default_save_to_gpm=*/false,
            /*simulate_user_activation=*/true, subframe_1);
    ASSERT_NE(last_manual_entry_dialog_controller_, nullptr);
    {
      base::HistogramTester histograms;
      SimulateTransientUserActivation(subframe_2);
      base::test::TestFuture<chrome::mojom::RequestAgentAuthenticationResult>
          blocked_share;
      remote_2->RequestAgentAuthentication(
          gaia, "example.com", "task_s_block",
          chrome::mojom::RequestAgentAuthenticationOptions::New(),
          blocked_share.GetCallback());
      EXPECT_EQ(blocked_share.Get(),
                chrome::mojom::RequestAgentAuthenticationResult::kFailed);
      histograms.ExpectUniqueSample(
          kSearchResultHistogram,
          RemoteActorCredentialSharingResult::kRequestAlreadyInProgress, 1);
    }
    last_manual_entry_dialog_controller_->Cancel();
    EXPECT_EQ(manual_result.Get(), MojoResult::kCancelled);
  }
}

TEST_F(RemoteActorCredentialSharingImplTest,
       SearchSubframe_ManualAuthentication_RejectsDisallowedContextsAndFlags) {
  auto expect_bad_message = [&](content::RenderFrameHost* subframe,
                                std::string_view expected_substr) {
    ASSERT_NE(subframe, nullptr);
    mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
        BindForFrame(subframe);
    SimulateTransientUserActivation(subframe);
    MockBadMessageHelper bad_message_helper;
    base::test::TestFuture<std::string> bad_message_future;
    EXPECT_CALL(bad_message_helper, OnBadMessage)
        .WillOnce([&bad_message_future](const std::string& error) {
          bad_message_future.SetValue(error);
        });
    remote->RequestAgentManualAuthentication(
        chrome::mojom::RequestAgentManualAuthenticationOptions::New(
            "123456789", "example.com", "task_manual",
            /*default_save_to_gpm=*/false),
        base::DoNothing());
    EXPECT_THAT(bad_message_future.Get(), testing::HasSubstr(expected_substr));
  };

  // 1. Search manual-auth flag disabled (even when Gemini manual-auth flag is
  //    enabled) -> feature-disabled bad message.
  {
    SCOPED_TRACE("search manual auth flag disabled");
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures(
        /*enabled_features=*/
        {features::kRemoteActorCredentialSharingSearch,
         features::kRemoteActorCredentialSharingSearchIframe,
         features::kRemoteActorCredentialSharingOriginIsolation,
         features::kRemoteActorManualAuthentication},
        /*disabled_features=*/
        {features::kRemoteActorManualAuthenticationSearch});
    RecreateWebContentsWithIsolatedSearchAndNavigate(GURL(kGoogleOrigin));
    expect_bad_message(
        CreateSubframe(main_rfh(), "search_flag_off", GURL(kSearchOrigin)),
        "RemoteActorCredentialSharing: Manual authentication feature disabled");
  }

  // 2. Search iframe kill switch disabled -> subframe bad message.
  {
    SCOPED_TRACE("search iframe kill switch disabled");
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures(
        /*enabled_features=*/
        {features::kRemoteActorCredentialSharingSearch,
         features::kRemoteActorCredentialSharingOriginIsolation,
         features::kRemoteActorManualAuthenticationSearch},
        /*disabled_features=*/
        {features::kRemoteActorCredentialSharingSearchIframe});
    RecreateWebContentsWithIsolatedSearchAndNavigate(GURL(kGoogleOrigin));
    expect_bad_message(
        CreateSubframe(main_rfh(), "search_kill_off", GURL(kSearchOrigin)),
        "RemoteActorCredentialSharing: Manual authentication request from "
        "subframe");
  }

  // 3. Wrong embedder, nested grandchild iframe, and isolated Gemini iframe ->
  //    subframe bad message.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures(
        /*enabled_features=*/
        {features::kRemoteActorCredentialSharingSearch,
         features::kRemoteActorCredentialSharingSearchIframe,
         features::kRemoteActorCredentialSharingOriginIsolation,
         features::kRemoteActorManualAuthentication,
         features::kRemoteActorManualAuthenticationSearch},
        /*disabled_features=*/{});

    {
      SCOPED_TRACE("wrong embedder");
      RecreateWebContentsWithIsolatedSearchAndNavigate(
          GURL("https://evil.example"));
      expect_bad_message(
          CreateSubframe(main_rfh(), "evil_embedder", GURL(kSearchOrigin)),
          "RemoteActorCredentialSharing: Manual authentication request from "
          "subframe");
    }

    {
      SCOPED_TRACE("nested grandchild iframe");
      RecreateWebContentsWithIsolatedSearchAndNavigate(GURL(kGoogleOrigin));
      content::RenderFrameHost* middle =
          CreateSubframe(main_rfh(), "middle", GURL(kGoogleOrigin));
      ASSERT_NE(middle, nullptr);
      expect_bad_message(
          CreateSubframe(middle, "grandchild", GURL(kSearchOrigin)),
          "RemoteActorCredentialSharing: Manual authentication request from "
          "subframe");
    }

    {
      SCOPED_TRACE("isolated gemini iframe");
      content::ChildProcessSecurityPolicy::GetInstance()
          ->AddFutureIsolatedOrigins(
              {url::Origin::Create(GURL(kGeminiOrigin))},
              content::ChildProcessSecurityPolicy::IsolatedOriginSource::TEST,
              profile());
      RecreateWebContentsWithIsolatedSearchAndNavigate(GURL(kGoogleOrigin));
      expect_bad_message(
          CreateSubframe(main_rfh(), "gemini_iframe", GURL(kGeminiOrigin)),
          "RemoteActorCredentialSharing: Manual authentication request from "
          "subframe");
    }
  }
}

TEST_F(RemoteActorCredentialSharingImplTest,
       RequestAgentAuthentication_ErrorDetailsFlagDisabledClampsResults) {
  using MojoResult = chrome::mojom::RequestAgentAuthenticationResult;

  // Signed-out -> clamped to kFailed.
  NavigateAndCommit(GURL(kGeminiOrigin));
  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing>
      signed_out_remote = BindForFrame(main_rfh());
  EXPECT_EQ(RequestAuthResult(signed_out_remote, "123456789"),
            MojoResult::kFailed);

  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow();
  const std::string gaia = account_info_.GetGaiaId().ToString();

  // No passwords and profile mismatch -> clamped to kFailed.
  EXPECT_EQ(RequestAuthResult(remote, gaia), MojoResult::kFailed);
  EXPECT_EQ(RequestAuthResult(remote, "wrong_gaia_id"), MojoResult::kFailed);

  // Off-the-record (Incognito) -> clamped to kFailed.
  {
    TestingProfile* otr_profile =
        TestingProfile::Builder().BuildIncognito(profile());
    auto [otr_contents, otr_remote] = CreateBoundGeminiContents(
        otr_profile, /*attach_password_manager_client=*/true);
    EXPECT_EQ(RequestAuthResult(otr_remote, gaia, "example.com", "task_otr",
                                /*simulate_user_activation=*/true,
                                /*user_has_already_consented=*/false,
                                otr_contents->GetPrimaryMainFrame()),
              MojoResult::kFailed);
  }

  AddProfileLogin();

  // Dialog cancel and Passbox upload failure -> clamped to kFailed; success ->
  // kSuccess.
  {
    base::test::TestFuture<MojoResult> cancel_future =
        StartAuthResultAndWaitForDialog(remote, "task_cancel");
    SimulateDialogSelection(std::nullopt);
    EXPECT_EQ(cancel_future.Get(), MojoResult::kFailed);
  }
  for (bool share_ok : {false, true}) {
    base::test::TestFuture<MojoResult> future =
        StartAuthResultAndWaitForDialog(remote, share_ok ? "task_ok" : "t_err");
    EXPECT_CALL(*mock_sharing_service_, SharePassword)
        .WillOnce(base::test::RunOnceCallback<1>(share_ok));
    SimulateDialogSelection(*last_dialog_credentials_[0]);
    EXPECT_EQ(future.Get(),
              share_ok ? MojoResult::kSuccess : MojoResult::kFailed);
  }
}

TEST_F(RemoteActorCredentialSharingImplTest,
       RequestAgentAuthentication_ErrorDetailsFlagEnabledMapsOutcomes) {
  base::test::ScopedFeatureList enable_error_details(
      features::kRemoteActorCredentialSharingErrorDetails);
  using MojoResult = chrome::mojom::RequestAgentAuthenticationResult;

  // 1. Signed-out profile -> kAccountMismatch.
  NavigateAndCommit(GURL(kGeminiOrigin));
  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing>
      signed_out_remote = BindForFrame(main_rfh());
  EXPECT_EQ(RequestAuthResult(signed_out_remote, "123456789"),
            MojoResult::kAccountMismatch);

  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow();
  const std::string gaia = account_info_.GetGaiaId().ToString();

  // 2. No saved passwords and "Never saved" (`blocked_by_user`) both collapse
  //    to kNoPassword.
  EXPECT_EQ(RequestAuthResult(remote, gaia), MojoResult::kNoPassword);
  {
    StoredCredential never_saved;
    never_saved.url = GURL("https://neversaved.example/");
    never_saved.signon_realm = "https://neversaved.example/";
    never_saved.blocked_by_user = true;
    base::test::TestFuture<void> added;
    profile_store_->AddLogin(std::move(never_saved), added.GetCallback());
    ASSERT_TRUE(added.Wait());
    EXPECT_EQ(RequestAuthResult(remote, gaia, "neversaved.example"),
              MojoResult::kNoPassword);
  }

  // 3. Profile mismatch and persistent auth error -> kAccountMismatch.
  EXPECT_EQ(RequestAuthResult(remote, "wrong_gaia_id"),
            MojoResult::kAccountMismatch);
  identity_test_env_adaptor_->identity_test_env()
      ->UpdatePersistentErrorOfRefreshTokenForAccount(
          account_info_.GetAccountId(),
          GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
              GoogleServiceAuthError::InvalidGaiaCredentialsReason::
                  CREDENTIALS_REJECTED_BY_SERVER));
  EXPECT_EQ(RequestAuthResult(remote, gaia), MojoResult::kAccountMismatch);
  identity_test_env_adaptor_->identity_test_env()
      ->UpdatePersistentErrorOfRefreshTokenForAccount(
          account_info_.GetAccountId(),
          GoogleServiceAuthError::AuthErrorNone());

  // 4. Locked sync vault and disabled sync/account storage stay opaque kFailed.
  SetPassphraseRequired(true);
  EXPECT_EQ(RequestAuthResult(remote, gaia), MojoResult::kFailed);
  SetPassphraseRequired(false);
  SetVaultLocked(true);
  EXPECT_EQ(RequestAuthResult(remote, gaia), MojoResult::kFailed);
  SetVaultLocked(false);
  ON_CALL(*mock_sync_service_, IsLocalSyncEnabled())
      .WillByDefault(Return(true));
  EXPECT_EQ(RequestAuthResult(remote, gaia), MojoResult::kFailed);
  ON_CALL(*mock_sync_service_, IsLocalSyncEnabled())
      .WillByDefault(Return(false));

  // 5. Enterprise policy disabled -> opaque kFailed (takes precedence over
  //    wrong gaia / OTR).
  auto run_with_policy_disabled = [&](auto fn) {
    base::HistogramTester histograms;
    profile()->GetTestingPrefService()->SetManagedPref(
        glic::prefs::kGlicSparkPolicySettings,
        base::Value(
            static_cast<int>(glic::prefs::GlicSparkPolicyState::kDisabled)));
    fn();
    profile()->GetTestingPrefService()->RemoveManagedPref(
        glic::prefs::kGlicSparkPolicySettings);
    histograms.ExpectUniqueSample(
        kResultHistogram, RemoteActorCredentialSharingResult::kBlockedByPolicy,
        1);
  };
  run_with_policy_disabled([&] {
    EXPECT_EQ(RequestAuthResult(remote, "wrong_gaia_id"), MojoResult::kFailed);
  });

  // 6. OTR -> kAccountMismatch, but general preconditions (invalid domain,
  //    empty task_id, missing client, disabled policy) win with kFailed.
  {
    TestingProfile* otr_profile =
        TestingProfile::Builder().BuildIncognito(profile());
    auto [otr_contents, otr_remote] = CreateBoundGeminiContents(
        otr_profile, /*attach_password_manager_client=*/true);
    content::RenderFrameHost* otr_rfh = otr_contents->GetPrimaryMainFrame();
    auto request_otr = [&](const std::string& domain,
                           const std::string& task_id) {
      return RequestAuthResult(otr_remote, gaia, domain, task_id,
                               /*simulate_user_activation=*/true,
                               /*user_has_already_consented=*/false, otr_rfh);
    };
    EXPECT_EQ(request_otr("example.com", "task_otr"),
              MojoResult::kAccountMismatch);
    run_with_policy_disabled([&] {
      EXPECT_EQ(request_otr("example.com", "task_pol"), MojoResult::kFailed);
    });
    for (const auto& [domain, task_id] :
         std::initializer_list<std::pair<std::string, std::string>>{
             {"accounts.google.com", "task_gaia"}, {"example.com", ""}}) {
      base::HistogramTester histograms;
      EXPECT_EQ(request_otr(domain, task_id), MojoResult::kFailed);
      histograms.ExpectUniqueSample(
          kResultHistogram, RemoteActorCredentialSharingResult::kOtherError, 1);
    }
    auto [otr_no_client_contents, otr_no_client_remote] =
        CreateBoundGeminiContents(otr_profile,
                                  /*attach_password_manager_client=*/false);
    base::HistogramTester histograms;
    EXPECT_EQ(RequestAuthResult(otr_no_client_remote, gaia, "example.com",
                                "task_no_client",
                                /*simulate_user_activation=*/true,
                                /*user_has_already_consented=*/false,
                                otr_no_client_contents->GetPrimaryMainFrame()),
              MojoResult::kFailed);
    histograms.ExpectUniqueSample(
        kResultHistogram, RemoteActorCredentialSharingResult::kOtherError, 1);
  }

  AddProfileLogin();

  // 7. Concurrent request (even with wrong gaia) -> kFailed; cancel ->
  //    kCancelled; upload failure -> kUploadFailed; success -> kSuccess.
  {
    base::test::TestFuture<MojoResult> cancel_future =
        StartAuthResultAndWaitForDialog(remote, "task_cancel");
    EXPECT_EQ(RequestAuthResult(remote, "wrong_gaia_id"), MojoResult::kFailed);
    SimulateDialogSelection(std::nullopt);
    EXPECT_EQ(cancel_future.Get(), MojoResult::kCancelled);
  }
  for (bool share_ok : {false, true}) {
    base::test::TestFuture<MojoResult> future =
        StartAuthResultAndWaitForDialog(remote, share_ok ? "task_ok" : "t_err");
    EXPECT_CALL(*mock_sharing_service_, SharePassword)
        .WillOnce(base::test::RunOnceCallback<1>(share_ok));
    SimulateDialogSelection(*last_dialog_credentials_[0]);
    EXPECT_EQ(future.Get(),
              share_ok ? MojoResult::kSuccess : MojoResult::kUploadFailed);
  }
}

TEST_F(RemoteActorCredentialSharingImplTest,
       RequestAgentAuthentication_ErrorDetailsClampsHiddenTabsAndRace) {
  base::test::ScopedFeatureList features;
  features.InitWithFeatures(
      {features::kRemoteActorCredentialSharingErrorDetails,
       features::kRemoteActorCredentialSharingAlreadyConsented},
      {});
  using MojoResult = chrome::mojom::RequestAgentAuthenticationResult;

  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow();
  const std::string gaia = account_info_.GetGaiaId().ToString();
  AddProfileLogin();

  // 1. Hidden primary main frame clamps UI-less granular outcomes to `kFailed`
  //    (no-password, saved-password, wrong gaia, OTR, and pre-consented YOLO
  //    share failure all collapse to `kFailed`).
  web_contents()->WasHidden();
  EXPECT_EQ(RequestAuthResult(remote, gaia, "nopassword.example"),
            MojoResult::kFailed);
  EXPECT_EQ(RequestAuthResult(remote, gaia, "example.com"),
            MojoResult::kFailed);
  EXPECT_EQ(dialog_shown_count_, 0);
  EXPECT_EQ(RequestAuthResult(remote, "wrong_gaia_id"), MojoResult::kFailed);

  EXPECT_CALL(*mock_sharing_service_, SharePassword)
      .WillOnce(base::test::RunOnceCallback<1>(false));
  EXPECT_EQ(RequestAuthResult(remote, gaia, "example.com", "task_hidden_yolo",
                              /*simulate_user_activation=*/true,
                              /*user_has_already_consented=*/true),
            MojoResult::kFailed);

  {
    TestingProfile* otr_profile =
        TestingProfile::Builder().BuildIncognito(profile());
    auto [otr_contents, otr_remote] = CreateBoundGeminiContents(
        otr_profile, /*attach_password_manager_client=*/true);
    otr_contents->WasHidden();
    EXPECT_EQ(RequestAuthResult(otr_remote, gaia, "example.com", "task_otr",
                                /*simulate_user_activation=*/true,
                                /*user_has_already_consented=*/false,
                                otr_contents->GetPrimaryMainFrame()),
              MojoResult::kFailed);
  }

  // 2. Cancelling an already-shown dialog while occluded/hidden still returns
  //    `kCancelled` while the frame stays active in the primary page.
  web_contents()->WasShown();
  {
    base::test::TestFuture<MojoResult> cancel_future =
        StartAuthResultAndWaitForDialog(remote, "task_occluded_cancel");
    web_contents()->WasHidden();
    SimulateDialogSelection(std::nullopt);
    EXPECT_EQ(cancel_future.Get(), MojoResult::kCancelled);
  }

  // 3. Mid-flight visibility race: visible at call time, hidden before async
  //    `GetLogins()` completes -> clamped to `kFailed` (not `kNoPassword`).
  web_contents()->WasShown();
  RemoteActorCredentialSharingImpl* impl =
      RemoteActorCredentialSharingImpl::GetForCurrentDocument(main_rfh());
  ASSERT_NE(impl, nullptr);
  SimulateTransientUserActivation(main_rfh());
  {
    base::HistogramTester histograms;
    base::test::TestFuture<MojoResult> race_result;
    impl->RequestAgentAuthentication(
        gaia, "nopassword.example", "task_hidden_midflight",
        chrome::mojom::RequestAgentAuthenticationOptions::New(),
        race_result.GetCallback());
    ASSERT_FALSE(race_result.IsReady());
    web_contents()->WasHidden();
    EXPECT_EQ(race_result.Get(), MojoResult::kFailed);
    histograms.ExpectUniqueSample(
        kResultHistogram, RemoteActorCredentialSharingResult::kNoPasswordsFound,
        1);
  }

  // 4. Mid-flight navigation while `GetLogins()` is in flight -> `!IsActive()`
  //    / `!IsPrimary()` clamps `kNoPassword` to `kFailed`.
  web_contents()->WasShown();
  SimulateTransientUserActivation(main_rfh());
  {
    base::HistogramTester histograms;
    content::RenderFrameHost* old_rfh = main_rfh();
    base::test::TestFuture<MojoResult> nav_result;
    impl->RequestAgentAuthentication(
        gaia, "nopassword.example", "task_nav_midflight",
        chrome::mojom::RequestAgentAuthenticationOptions::New(),
        nav_result.GetCallback());
    ASSERT_FALSE(nav_result.IsReady());
    content::LeaveInPendingDeletionState(old_rfh);
    NavigateAndCommit(GURL("https://example.com/"));
    ASSERT_FALSE(old_rfh->IsActive());
    ASSERT_FALSE(old_rfh->GetPage().IsPrimary());
    EXPECT_EQ(nav_result.Get(), MojoResult::kFailed);
    histograms.ExpectUniqueSample(
        kResultHistogram, RemoteActorCredentialSharingResult::kNoPasswordsFound,
        1);
  }

  // 5. Cancelling an open dialog after the originating frame leaves the primary
  //    page clamps `kCancelled` to `kFailed`.
  NavigateAndCommit(GURL(kGeminiOrigin));
  remote = BindForFrame(main_rfh());
  {
    base::HistogramTester histograms;
    content::RenderFrameHost* old_rfh = main_rfh();
    base::test::TestFuture<MojoResult> nav_cancel =
        StartAuthResultAndWaitForDialog(remote, "task_nav_cancel");
    content::LeaveInPendingDeletionState(old_rfh);
    NavigateAndCommit(GURL("https://example.com/"));
    ASSERT_FALSE(old_rfh->IsActive());
    ASSERT_FALSE(old_rfh->GetPage().IsPrimary());
    SimulateDialogSelection(std::nullopt);
    EXPECT_EQ(nav_cancel.Get(), MojoResult::kFailed);
    histograms.ExpectUniqueSample(
        kResultHistogram,
        RemoteActorCredentialSharingResult::kUserCancelledDialog, 1);
  }
}

TEST_F(RemoteActorCredentialSharingImplTest,
       RequestAgentAuthentication_BackToBackInvalidGaiaNoIncognitoOracle) {
  base::test::ScopedFeatureList enable_error_details(
      features::kRemoteActorCredentialSharingErrorDetails);
  using MojoResult = chrome::mojom::RequestAgentAuthenticationResult;

  auto assert_back_to_back_mismatch =
      [&](mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing>&
              remote,
          content::RenderFrameHost* rfh) {
        SimulateTransientUserActivation(rfh);
        base::test::TestFuture<MojoResult> first;
        base::test::TestFuture<MojoResult> second;
        remote->RequestAgentAuthentication(
            "wrong_gaia_id", "example.com", "task_1",
            chrome::mojom::RequestAgentAuthenticationOptions::New(),
            first.GetCallback());
        remote->RequestAgentAuthentication(
            "wrong_gaia_id", "example.com", "task_2",
            chrome::mojom::RequestAgentAuthenticationOptions::New(),
            second.GetCallback());
        EXPECT_EQ(first.Get(), MojoResult::kAccountMismatch);
        EXPECT_EQ(second.Get(), MojoResult::kAccountMismatch);
      };

  // Signed-out regular profile.
  NavigateAndCommit(GURL(kGeminiOrigin));
  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing>
      signed_out_remote = BindForFrame(main_rfh());
  assert_back_to_back_mismatch(signed_out_remote, main_rfh());

  // Signed-in regular profile (normal, persistent auth error, vault-locked,
  // and local-sync-only).
  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow();
  assert_back_to_back_mismatch(remote, main_rfh());

  identity_test_env_adaptor_->identity_test_env()
      ->UpdatePersistentErrorOfRefreshTokenForAccount(
          account_info_.GetAccountId(),
          GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
              GoogleServiceAuthError::InvalidGaiaCredentialsReason::
                  CREDENTIALS_REJECTED_BY_SERVER));
  assert_back_to_back_mismatch(remote, main_rfh());
  identity_test_env_adaptor_->identity_test_env()
      ->UpdatePersistentErrorOfRefreshTokenForAccount(
          account_info_.GetAccountId(),
          GoogleServiceAuthError::AuthErrorNone());

  SetVaultLocked(true);
  assert_back_to_back_mismatch(remote, main_rfh());
  SetVaultLocked(false);

  ON_CALL(*mock_sync_service_, IsLocalSyncEnabled())
      .WillByDefault(Return(true));
  assert_back_to_back_mismatch(remote, main_rfh());
  ON_CALL(*mock_sync_service_, IsLocalSyncEnabled())
      .WillByDefault(Return(false));

  // Incognito profile matches regular-profile responses identically.
  TestingProfile* otr_profile =
      TestingProfile::Builder().BuildIncognito(profile());
  auto [otr_contents, otr_remote] = CreateBoundGeminiContents(
      otr_profile, /*attach_password_manager_client=*/true);
  assert_back_to_back_mismatch(otr_remote, otr_contents->GetPrimaryMainFrame());
}

}  // namespace

}  // namespace password_manager
