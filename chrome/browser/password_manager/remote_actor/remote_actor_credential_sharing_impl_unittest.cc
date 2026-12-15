// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/password_manager/remote_actor/remote_actor_credential_sharing_impl.h"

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
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/test/with_feature_override.h"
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
#include "components/password_manager/core/browser/password_store/password_form_converters.h"
#include "components/password_manager/core/browser/password_store/test_password_store.h"
#include "components/password_manager/core/browser/password_string.h"
#include "components/password_manager/core/browser/remote_actor/remote_actor_credential_sharing_result.h"
#include "components/password_manager/core/browser/remote_actor/remote_actor_credential_sharing_service.h"
#include "components/password_manager/core/common/password_manager_pref_names.h"
#include "components/password_manager/core/common/remote_actor/remote_actor_credential_sharing_policy.h"
#include "components/password_manager/core/common/remote_actor/remote_actor_features.h"
#include "components/policy/core/common/management/scoped_management_service_override_for_testing.h"
#include "components/sync/test/mock_sync_service.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/render_frame_host_test_support.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "mojo/public/cpp/system/functions.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "url/gurl.h"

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
constexpr char kGeminiOrigin[] = "https://gemini.google.com";
constexpr char kSearchOrigin[] = "https://search.google.com";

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
  RemoteActorCredentialSharingImplTest() {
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

  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing>
  BindForFrame(content::RenderFrameHost* rfh) {
    RemoteActorCredentialSharingImpl::CreateForCurrentDocument(
        rfh, base::BindRepeating(
                 &RemoteActorCredentialSharingImplTest::CreateTestDialog,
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

  bool RequestAuth(mojo::AssociatedRemote<
                       chrome::mojom::RemoteActorCredentialSharing>& remote,
                   const std::string& gaia_id = "123456789",
                   const std::string& domain = "example.com",
                   const std::string& task_id = "actor_id",
                   bool simulate_user_activation = true,
                   bool user_has_already_consented = false) {
    if (simulate_user_activation) {
      content::RenderFrameHostTester::For(main_rfh())->SimulateUserActivation();
    }
    base::test::TestFuture<bool> result;
    auto options = chrome::mojom::RequestAgentAuthenticationOptions::New();
    options->user_has_already_consented = user_has_already_consented;
    remote->RequestAgentAuthentication(
        gaia_id, domain, task_id, std::move(options), result.GetCallback());
    return result.Get();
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
        std::move(options), result.GetCallback());
    dialog_shown_future.Get();
    return result;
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

  base::test::TestFuture<bool> result;
  remote->RequestAgentAuthentication(
      /*gaia_id=*/"123456789",
      /*domain=*/"example.com",
      /*task_id=*/"actor_id",
      chrome::mojom::RequestAgentAuthenticationOptions::New(),
      result.GetCallback());
  EXPECT_FALSE(result.Get());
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

  base::test::TestFuture<bool> result;
  remote->RequestAgentAuthentication(
      account_info_.GetGaiaId().ToString(), "example.com", "actor_id",
      chrome::mojom::RequestAgentAuthenticationOptions::New(),
      result.GetCallback());
  EXPECT_FALSE(result.Get());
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

  base::test::TestFuture<bool> result;
  remote->RequestAgentAuthentication(
      account_info_.GetGaiaId().ToString(), "example.com", "actor_id",
      chrome::mojom::RequestAgentAuthenticationOptions::New(),
      result.GetCallback());
  EXPECT_FALSE(result.Get());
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
       SaveAgentPassword_IsolatedFromActiveSharingFlow) {
  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow();
  AddProfileLogin();

  // Start a sharing flow so `controller_` is active with the dialog open.
  base::test::TestFuture<bool> share_result =
      StartAuthAndWaitForDialog(remote, "actor_id");
  ASSERT_EQ(dialog_shown_count_, 1);

  // Concurrent `SaveAgentPassword` runs on its own `save_controller_` and
  // succeeds without clobbering the active sharing dialog.
  EXPECT_EQ(SavePassword(remote, account_info_.GetGaiaId().ToString(),
                         "newsite.example", u"bob", u"pw456"),
            chrome::mojom::SaveAgentPasswordResult::kSuccess);

  // The sharing dialog can still complete normally afterward.
  EXPECT_CALL(*mock_sharing_service_, SharePassword)
      .WillOnce(base::test::RunOnceCallback<1>(true));
  ASSERT_EQ(last_dialog_credentials_.size(), 1u);
  SimulateDialogSelection(*last_dialog_credentials_[0]);
  EXPECT_TRUE(share_result.Get());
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
      /*enabled_features=*/{features::kRemoteActorManualAuthentication,
                            features::kRemoteActorCredentialSharingSearch},
      /*disabled_features=*/{});
  MockBadMessageHelper bad_message_helper;
  EXPECT_CALL(bad_message_helper, OnBadMessage).Times(0);

  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow(GURL(kSearchOrigin), /*sign_in=*/false);
  base::test::TestFuture<chrome::mojom::RequestAgentManualAuthenticationResult>
      result;
  remote->RequestAgentManualAuthentication(
      chrome::mojom::RequestAgentManualAuthenticationOptions::New(
          "gaia", "example.com", "task_1", /*default_save_to_gpm=*/false),
      result.GetCallback());
  EXPECT_EQ(result.Get(),
            chrome::mojom::RequestAgentManualAuthenticationResult::kFailed);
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

  base::test::TestFuture<chrome::mojom::RequestAgentManualAuthenticationResult>
      result;
  remote->RequestAgentManualAuthentication(
      chrome::mojom::RequestAgentManualAuthenticationOptions::New(
          "gaia", "example.com", "task_1", /*default_save_to_gpm=*/false),
      result.GetCallback());
  EXPECT_EQ(result.Get(),
            chrome::mojom::RequestAgentManualAuthenticationResult::kFailed);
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

}  // namespace

}  // namespace password_manager
