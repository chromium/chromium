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
#include "components/keyed_service/core/keyed_service.h"
#include "components/omnibox/browser/omnibox_pref_names.h"
#include "components/password_manager/core/browser/password_form.h"
#include "components/password_manager/core/browser/password_store/password_form_converters.h"
#include "components/password_manager/core/browser/password_store/test_password_store.h"
#include "components/password_manager/core/browser/password_string.h"
#include "components/password_manager/core/browser/remote_actor/remote_actor_credential_sharing_service.h"
#include "components/password_manager/core/common/password_manager_pref_names.h"
#include "components/password_manager/core/common/remote_actor/remote_actor_credential_sharing_policy.h"
#include "components/password_manager/core/common/remote_actor/remote_actor_features.h"
#include "components/policy/core/common/management/scoped_management_service_override_for_testing.h"
#include "components/sync/test/mock_sync_service.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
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
#include "url/origin.h"

namespace password_manager {

namespace {

using testing::_;
using testing::Return;

constexpr int kAIModeAllowed = 0;
constexpr int kAIModeDisabled = 1;
constexpr char kGeminiOrigin[] = "https://gemini.google.com";
constexpr char kSearchOrigin[] = "https://search.google.com";
constexpr char kResultHistogram[] =
    "PasswordManager.RemoteActorCredentialSharing.Result";
constexpr char kGeminiResultHistogram[] =
    "PasswordManager.RemoteActorCredentialSharing.Gemini.Result";
constexpr char kSearchResultHistogram[] =
    "PasswordManager.RemoteActorCredentialSharing.Search.Result";

class MockBadMessageHelper {
 public:
  MockBadMessageHelper() {
    mojo::SetDefaultProcessErrorHandler(base::BindRepeating(
        &MockBadMessageHelper::OnBadMessage, base::Unretained(this)));
  }
  ~MockBadMessageHelper() {
    mojo::SetDefaultProcessErrorHandler(base::NullCallback());
  }

  MOCK_METHOD(void, OnBadMessage, (const std::string& error));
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

std::unique_ptr<KeyedService> CreateMockRemoteActorCredentialSharingService(
    content::BrowserContext* context) {
  return std::make_unique<
      testing::NiceMock<MockRemoteActorCredentialSharingService>>();
}

}  // namespace
class RemoteActorCredentialSharingImplTest
    : public ChromeRenderViewHostTestHarness {
 public:
  RemoteActorCredentialSharingImplTest() {
    feature_list_.InitWithFeatures(
        /*enabled_features=*/
        {features::kRemoteActorCredentialSharing,
         features::kRemoteActorCredentialSharingAlreadyConsented,
         features::kRemoteActorCredentialSharingRequireUserActivation,
         features::kRemoteActorCredentialSharingSaveNewCredential},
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
    ChromePasswordManagerClient::CreateForWebContents(web_contents());
  }

  void TearDown() override {
    last_dialog_controller_ = nullptr;
    popup_opener_.reset();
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
        .WillByDefault(
            testing::Return(syncer::SyncService::DisableReasonSet()));
    ON_CALL(*mock_sync_service_, GetTransportState())
        .WillByDefault(testing::Return(
            active ? syncer::SyncService::TransportState::ACTIVE
                   : syncer::SyncService::TransportState::DISABLED));
    ON_CALL(*mock_sync_service_, HasSyncConsent())
        .WillByDefault(testing::Return(active));
    ON_CALL(*mock_sync_service_->GetMockUserSettings(),
            IsInitialSyncFeatureSetupComplete())
        .WillByDefault(testing::Return(active));
    ON_CALL(*mock_sync_service_->GetMockUserSettings(), GetSelectedTypes())
        .WillByDefault(testing::Return(
            active ? syncer::UserSelectableTypeSet(
                         {syncer::UserSelectableType::kPasswords})
                   : syncer::UserSelectableTypeSet()));
    ON_CALL(*mock_sync_service_, GetActiveDataTypes())
        .WillByDefault(
            testing::Return(active ? syncer::DataTypeSet({syncer::PASSWORDS})
                                   : syncer::DataTypeSet()));
  }

  void CreateImpl(content::RenderFrameHost* rfh = nullptr) {
    if (!rfh) {
      rfh = main_rfh();
    }
    RemoteActorCredentialSharingImpl::CreateForCurrentDocument(
        rfh, base::BindRepeating(
                 &RemoteActorCredentialSharingImplTest::CreateTestDialog,
                 base::Unretained(this)));
  }
  std::unique_ptr<RemoteActorSelectionDialogController> CreateTestDialog(
      content::WebContents* web_contents,
      std::vector<std::unique_ptr<PasswordForm>> credentials,
      const std::string& credential_domain,
      base::OnceCallback<void(std::optional<PasswordForm>)> callback) {
    ++dialog_shown_count_;
    last_dialog_credentials_ = std::move(credentials);
    last_dialog_credential_domain_ = credential_domain;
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
    CreateImpl(rfh);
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

  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing>
  SetUpPopupAndBind(const GURL& opener_url,
                    ::ui::mojom::WindowOpenDisposition disposition,
                    bool has_user_gesture) {
    popup_opener_ = CreateTestWebContents();
    content::NavigationSimulator::NavigateAndCommitFromBrowser(
        popup_opener_.get(), opener_url);
    content::WebContentsTester::For(web_contents())
        ->SetOpener(popup_opener_.get());
    content::WebContentsTester::For(web_contents())
        ->SetOriginalWindowOpenDisposition(disposition);

    auto navigation = content::NavigationSimulator::CreateRendererInitiated(
        GURL(kGeminiOrigin), main_rfh());
    navigation->SetHasUserGesture(has_user_gesture);
    navigation->Commit();
    main_rfh()->GetProcess()->Init();
    content::RenderFrameHostTester::For(main_rfh())
        ->InitializeRenderFrameIfNeeded();
    return BindForFrame(main_rfh());
  }

  void AddProfileLogin(std::u16string_view username = u"user",
                       std::u16string_view password = u"pass") {
    PasswordForm form;
    form.signon_realm = "https://example.com/";
    form.url = GURL("https://example.com");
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

  AccountInfo account_info_;

  // Dialog tracking
  int dialog_shown_count_ = 0;
  std::vector<std::unique_ptr<PasswordForm>> last_dialog_credentials_;
  std::string last_dialog_credential_domain_;
  base::OnceCallback<void(std::optional<PasswordForm>)> last_dialog_callback_;
  base::OnceClosure dialog_shown_quit_closure_;
  raw_ptr<StubRemoteActorSelectionDialogController> last_dialog_controller_ =
      nullptr;
  std::unique_ptr<content::WebContents> popup_opener_;

 private:
  policy::ScopedManagementServiceOverrideForTesting
      platform_management_service_override_{
          policy::ManagementServiceFactory::GetForPlatform(),
          policy::EnterpriseManagementAuthority::NONE};
  base::test::ScopedFeatureList feature_list_;
};

// Verify that when the feature flag kRemoteActorCredentialSharing is enabled,
// binding the receiver succeeds on the whitelisted origins, and authentication
// request works.
TEST_F(RemoteActorCredentialSharingImplTest,
       FeatureEnabledWhitelistedOriginSucceeds) {
  NavigateAndCommit(GURL("https://gemini.google.com"));
  content::RenderFrameHostTester::For(main_rfh())
      ->InitializeRenderFrameIfNeeded();
  CreateImpl();

  RemoteActorCredentialSharingImpl* impl =
      RemoteActorCredentialSharingImpl::GetForCurrentDocument(main_rfh());
  ASSERT_NE(impl, nullptr);

  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote;
  impl->Bind(remote.BindNewEndpointAndPassDedicatedReceiver());

  // Call RequestAgentAuthentication (expected false because not signed in).
  content::RenderFrameHostTester::For(main_rfh())->SimulateUserActivation();
  base::test::TestFuture<bool> result;
  remote->RequestAgentAuthentication(
      /*gaia_id=*/"123456789",
      /*domain=*/"example.com",
      /*task_id=*/"actor_id",
      chrome::mojom::RequestAgentAuthenticationOptions::New(),
      result.GetCallback());
  EXPECT_FALSE(result.Get());
}

// Verify that when the feature flag kRemoteActorCredentialSharing is enabled,
// binding the receiver succeeds on the sandbox whitelisted origin.
TEST_F(RemoteActorCredentialSharingImplTest,
       FeatureEnabledSandboxOriginSucceeds) {
  NavigateAndCommit(GURL("https://gemini-preprod.corp.google.com"));
  content::RenderFrameHostTester::For(main_rfh())
      ->InitializeRenderFrameIfNeeded();
  CreateImpl();

  RemoteActorCredentialSharingImpl* impl =
      RemoteActorCredentialSharingImpl::GetForCurrentDocument(main_rfh());
  ASSERT_NE(impl, nullptr);

  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote;
  impl->Bind(remote.BindNewEndpointAndPassDedicatedReceiver());

  // Call RequestAgentAuthentication (expected false).
  content::RenderFrameHostTester::For(main_rfh())->SimulateUserActivation();
  base::test::TestFuture<bool> result;
  remote->RequestAgentAuthentication(
      /*gaia_id=*/"123456789",
      /*domain=*/"example.com",
      /*task_id=*/"actor_id",
      chrome::mojom::RequestAgentAuthenticationOptions::New(),
      result.GetCallback());
  EXPECT_FALSE(result.Get());
}

// Verify behavior with extremely long strings.
TEST_F(RemoteActorCredentialSharingImplTest,
       RequestWithExtremelyLongArguments) {
  NavigateAndCommit(GURL("https://gemini.google.com"));
  content::RenderFrameHostTester::For(main_rfh())
      ->InitializeRenderFrameIfNeeded();
  CreateImpl();

  RemoteActorCredentialSharingImpl* impl =
      RemoteActorCredentialSharingImpl::GetForCurrentDocument(main_rfh());
  ASSERT_NE(impl, nullptr);

  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote;
  impl->Bind(remote.BindNewEndpointAndPassDedicatedReceiver());

  content::RenderFrameHostTester::For(main_rfh())->SimulateUserActivation();
  std::string long_string(1000000, 'a');

  MockBadMessageHelper bad_message_helper;
  base::test::TestFuture<std::string> bad_message_future;
  EXPECT_CALL(bad_message_helper, OnBadMessage)
      .WillOnce([&bad_message_future](const std::string& error) {
        bad_message_future.SetValue(error);
      });

  remote->RequestAgentAuthentication(
      /*gaia_id=*/long_string,
      /*domain=*/"example.com",
      /*task_id=*/long_string,
      chrome::mojom::RequestAgentAuthenticationOptions::New(),
      base::DoNothing());
  EXPECT_THAT(
      bad_message_future.Get(),
      testing::HasSubstr(
          "RemoteActorCredentialSharing: Argument length limit exceeded"));
}

// Verify behavior with special/null characters.
TEST_F(RemoteActorCredentialSharingImplTest, RequestWithSpecialCharacters) {
  NavigateAndCommit(GURL("https://gemini.google.com"));
  content::RenderFrameHostTester::For(main_rfh())
      ->InitializeRenderFrameIfNeeded();
  CreateImpl();

  RemoteActorCredentialSharingImpl* impl =
      RemoteActorCredentialSharingImpl::GetForCurrentDocument(main_rfh());
  ASSERT_NE(impl, nullptr);

  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote;
  impl->Bind(remote.BindNewEndpointAndPassDedicatedReceiver());

  content::RenderFrameHostTester::For(main_rfh())->SimulateUserActivation();
  base::test::TestFuture<bool> result;
  remote->RequestAgentAuthentication(
      /*gaia_id=*/"gaia\0id",
      /*domain=*/"example.com",
      /*task_id=*/"actor\nhack",
      chrome::mojom::RequestAgentAuthenticationOptions::New(),
      result.GetCallback());
  EXPECT_FALSE(result.Get());
}

// Verify that calling RequestAgentAuthentication from a subframe
// triggers a bad message.
TEST_F(RemoteActorCredentialSharingImplTest,
       SubframeRequestTriggersBadMessage) {
  NavigateAndCommit(GURL("https://gemini.google.com"));
  content::RenderFrameHostTester::For(main_rfh())
      ->InitializeRenderFrameIfNeeded();

  content::RenderFrameHost* subframe =
      content::NavigationSimulator::NavigateAndCommitFromDocument(
          GURL("https://gemini.google.com"),
          content::RenderFrameHostTester::For(main_rfh())
              ->AppendChild("subframe"));

  ASSERT_NE(subframe, nullptr);
  subframe->GetProcess()->Init();

  CreateImpl(subframe);
  RemoteActorCredentialSharingImpl* impl =
      RemoteActorCredentialSharingImpl::GetForCurrentDocument(subframe);
  ASSERT_NE(impl, nullptr);

  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote;
  impl->Bind(remote.BindNewEndpointAndPassDedicatedReceiver());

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

// Verify that calling `RequestAgentAuthentication()` without user activation
// fails precondition validation and returns false.
TEST_F(RemoteActorCredentialSharingImplTest,
       RequestWithoutUserGestureReturnsFalse) {
  base::HistogramTester histograms;
  NavigateAndCommit(GURL("https://gemini.google.com"));
  content::RenderFrameHostTester::For(main_rfh())
      ->InitializeRenderFrameIfNeeded();
  CreateImpl();

  RemoteActorCredentialSharingImpl* impl =
      RemoteActorCredentialSharingImpl::GetForCurrentDocument(main_rfh());
  ASSERT_NE(impl, nullptr);

  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote;
  impl->Bind(remote.BindNewEndpointAndPassDedicatedReceiver());

  base::test::TestFuture<bool> result;
  remote->RequestAgentAuthentication(
      /*gaia_id=*/"123456789",
      /*domain=*/"example.com",
      /*task_id=*/"actor_id",
      chrome::mojom::RequestAgentAuthenticationOptions::New(),
      result.GetCallback());
  EXPECT_FALSE(result.Get());
  histograms.ExpectTotalCount(
      "PasswordManager.RemoteActorCredentialSharing.Result", 0);
}

// Verify that a popup with a same-site opener navigated with a user gesture can
// make a single `RequestAgentAuthentication()` call without in-popup transient
// user activation, and that a subsequent call without transient activation is
// rejected.
TEST_F(RemoteActorCredentialSharingImplTest,
       PopupWithUserInitiatedNavigationAllowsOneRequestWithoutGesture) {
  base::HistogramTester histograms;
  std::unique_ptr<content::WebContents> opener = CreateTestWebContents();
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      opener.get(), GURL("https://accounts.google.com"));
  content::WebContentsTester::For(web_contents())->SetOpener(opener.get());
  content::WebContentsTester::For(web_contents())
      ->SetOriginalWindowOpenDisposition(
          ::ui::mojom::WindowOpenDisposition::kNewPopup);

  auto navigation = content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://gemini.google.com"), main_rfh());
  navigation->SetHasUserGesture(true);
  navigation->Commit();
  main_rfh()->GetProcess()->Init();
  content::RenderFrameHostTester::For(main_rfh())
      ->InitializeRenderFrameIfNeeded();
  ASSERT_FALSE(main_rfh()->HasTransientUserActivation());
  ASSERT_TRUE(main_rfh()->IsLastCrossDocumentNavigationStartedByUser());

  CreateImpl();
  RemoteActorCredentialSharingImpl* impl =
      RemoteActorCredentialSharingImpl::GetForCurrentDocument(main_rfh());
  ASSERT_NE(impl, nullptr);

  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote;
  impl->Bind(remote.BindNewEndpointAndPassDedicatedReceiver());

  // First request in the popup without transient activation passes precondition
  // validation (and returns false because not signed in).
  base::test::TestFuture<bool> first_result;
  remote->RequestAgentAuthentication(
      /*gaia_id=*/"123456789",
      /*domain=*/"example.com",
      /*task_id=*/"actor_id",
      chrome::mojom::RequestAgentAuthenticationOptions::New(),
      first_result.GetCallback());
  EXPECT_FALSE(first_result.Get());
  histograms.ExpectUniqueSample(
      "PasswordManager.RemoteActorCredentialSharing.Result",
      RemoteActorCredentialSharingResult::kUserIdentityOrSyncStateInvalid, 1);

  // Second request in the same document without transient activation fails
  // precondition validation because the one-time popup activation was consumed.
  base::test::TestFuture<bool> second_result;
  remote->RequestAgentAuthentication(
      /*gaia_id=*/"123456789",
      /*domain=*/"example.com",
      /*task_id=*/"actor_id",
      chrome::mojom::RequestAgentAuthenticationOptions::New(),
      second_result.GetCallback());
  EXPECT_FALSE(second_result.Get());
  histograms.ExpectTotalCount(
      "PasswordManager.RemoteActorCredentialSharing.Result", 1);
}

// Verify that a popup with a cross-site opener still requires transient user
// activation even if its navigation was initiated by a user gesture.
TEST_F(RemoteActorCredentialSharingImplTest,
       PopupWithCrossSiteOpenerReturnsFalse) {
  base::HistogramTester histograms;
  std::unique_ptr<content::WebContents> opener = CreateTestWebContents();
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      opener.get(), GURL("https://example.com"));
  content::WebContentsTester::For(web_contents())->SetOpener(opener.get());
  content::WebContentsTester::For(web_contents())
      ->SetOriginalWindowOpenDisposition(
          ::ui::mojom::WindowOpenDisposition::kNewPopup);

  auto navigation = content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://gemini.google.com"), main_rfh());
  navigation->SetHasUserGesture(true);
  navigation->Commit();
  main_rfh()->GetProcess()->Init();
  content::RenderFrameHostTester::For(main_rfh())
      ->InitializeRenderFrameIfNeeded();
  ASSERT_FALSE(main_rfh()->HasTransientUserActivation());
  ASSERT_TRUE(main_rfh()->IsLastCrossDocumentNavigationStartedByUser());

  CreateImpl();
  RemoteActorCredentialSharingImpl* impl =
      RemoteActorCredentialSharingImpl::GetForCurrentDocument(main_rfh());
  ASSERT_NE(impl, nullptr);

  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote;
  impl->Bind(remote.BindNewEndpointAndPassDedicatedReceiver());

  base::test::TestFuture<bool> result;
  remote->RequestAgentAuthentication(
      /*gaia_id=*/"123456789",
      /*domain=*/"example.com",
      /*task_id=*/"actor_id",
      chrome::mojom::RequestAgentAuthenticationOptions::New(),
      result.GetCallback());
  EXPECT_FALSE(result.Get());
  histograms.ExpectTotalCount(
      "PasswordManager.RemoteActorCredentialSharing.Result", 0);
}

// Verify that a non-popup tab with a same-site opener still requires transient
// user activation even if its navigation was initiated by a user gesture.
TEST_F(RemoteActorCredentialSharingImplTest,
       NonPopupWithSameSiteOpenerReturnsFalse) {
  base::HistogramTester histograms;
  std::unique_ptr<content::WebContents> opener = CreateTestWebContents();
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      opener.get(), GURL("https://accounts.google.com"));
  content::WebContentsTester::For(web_contents())->SetOpener(opener.get());
  content::WebContentsTester::For(web_contents())
      ->SetOriginalWindowOpenDisposition(
          ::ui::mojom::WindowOpenDisposition::kNewForegroundTab);

  auto navigation = content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://gemini.google.com"), main_rfh());
  navigation->SetHasUserGesture(true);
  navigation->Commit();
  main_rfh()->GetProcess()->Init();
  content::RenderFrameHostTester::For(main_rfh())
      ->InitializeRenderFrameIfNeeded();
  ASSERT_FALSE(main_rfh()->HasTransientUserActivation());
  ASSERT_TRUE(main_rfh()->IsLastCrossDocumentNavigationStartedByUser());

  CreateImpl();
  RemoteActorCredentialSharingImpl* impl =
      RemoteActorCredentialSharingImpl::GetForCurrentDocument(main_rfh());
  ASSERT_NE(impl, nullptr);

  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote;
  impl->Bind(remote.BindNewEndpointAndPassDedicatedReceiver());

  base::test::TestFuture<bool> result;
  remote->RequestAgentAuthentication(
      /*gaia_id=*/"123456789",
      /*domain=*/"example.com",
      /*task_id=*/"actor_id",
      chrome::mojom::RequestAgentAuthenticationOptions::New(),
      result.GetCallback());
  EXPECT_FALSE(result.Get());
  histograms.ExpectTotalCount(
      "PasswordManager.RemoteActorCredentialSharing.Result", 0);
}

// Verify that a popup navigated without a user gesture still requires transient
// user activation.
TEST_F(RemoteActorCredentialSharingImplTest,
       PopupWithoutUserInitiatedNavigationReturnsFalse) {
  base::HistogramTester histograms;
  std::unique_ptr<content::WebContents> opener = CreateTestWebContents();
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      opener.get(), GURL("https://accounts.google.com"));
  content::WebContentsTester::For(web_contents())->SetOpener(opener.get());
  content::WebContentsTester::For(web_contents())
      ->SetOriginalWindowOpenDisposition(
          ::ui::mojom::WindowOpenDisposition::kNewPopup);

  auto navigation = content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://gemini.google.com"), main_rfh());
  navigation->SetHasUserGesture(false);
  navigation->Commit();
  main_rfh()->GetProcess()->Init();
  content::RenderFrameHostTester::For(main_rfh())
      ->InitializeRenderFrameIfNeeded();
  ASSERT_FALSE(main_rfh()->HasTransientUserActivation());
  ASSERT_FALSE(main_rfh()->IsLastCrossDocumentNavigationStartedByUser());

  CreateImpl();
  RemoteActorCredentialSharingImpl* impl =
      RemoteActorCredentialSharingImpl::GetForCurrentDocument(main_rfh());
  ASSERT_NE(impl, nullptr);

  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote;
  impl->Bind(remote.BindNewEndpointAndPassDedicatedReceiver());

  base::test::TestFuture<bool> result;
  remote->RequestAgentAuthentication(
      /*gaia_id=*/"123456789",
      /*domain=*/"example.com",
      /*task_id=*/"actor_id",
      chrome::mojom::RequestAgentAuthenticationOptions::New(),
      result.GetCallback());
  EXPECT_FALSE(result.Get());
  histograms.ExpectTotalCount(
      "PasswordManager.RemoteActorCredentialSharing.Result", 0);
}
TEST_F(RemoteActorCredentialSharingImplTest,
       RejectDuplicateRequestWhenRequestAlreadyInProgress) {
  base::HistogramTester histograms;
  SignIn("user@gmail.com");
  NavigateAndCommit(GURL("https://gemini.google.com"));
  content::RenderFrameHostTester::For(main_rfh())
      ->InitializeRenderFrameIfNeeded();
  CreateImpl();

  RemoteActorCredentialSharingImpl* impl =
      RemoteActorCredentialSharingImpl::GetForCurrentDocument(main_rfh());
  ASSERT_NE(impl, nullptr);

  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote;
  impl->Bind(remote.BindNewEndpointAndPassDedicatedReceiver());

  PasswordForm form;
  form.signon_realm = "https://example.com/";
  form.url = GURL("https://example.com");
  form.username_value = u"user";
  form.password_value = PasswordString(u"pass");
  form.in_store = PasswordForm::Store::kProfileStore;
  profile_store_->AddLogin(FromPasswordForm(form));

  content::RenderFrameHostTester::For(main_rfh())->SimulateUserActivation();
  base::test::TestFuture<bool> first_result;
  base::test::TestFuture<void> dialog_shown_future;
  dialog_shown_quit_closure_ = dialog_shown_future.GetCallback();
  remote->RequestAgentAuthentication(
      /*gaia_id=*/account_info_.GetGaiaId().ToString(),
      /*domain=*/"example.com", /*task_id=*/"actor_id",
      chrome::mojom::RequestAgentAuthenticationOptions::New(),
      first_result.GetCallback());

  dialog_shown_future.Get();

  // A second request while the first request is active (dialog shown) should be
  // immediately rejected with false and log kRequestAlreadyInProgress.
  content::RenderFrameHostTester::For(main_rfh())->SimulateUserActivation();
  base::test::TestFuture<bool> second_result;
  remote->RequestAgentAuthentication(
      /*gaia_id=*/account_info_.GetGaiaId().ToString(),
      /*domain=*/"example.com", /*task_id=*/"actor_id_2",
      chrome::mojom::RequestAgentAuthenticationOptions::New(),
      second_result.GetCallback());

  EXPECT_FALSE(second_result.Get());
  histograms.ExpectBucketCount(
      "PasswordManager.RemoteActorCredentialSharing.Result",
      RemoteActorCredentialSharingResult::kRequestAlreadyInProgress, 1);
  histograms.ExpectBucketCount(
      "PasswordManager.RemoteActorCredentialSharing.Gemini.Result",
      RemoteActorCredentialSharingResult::kRequestAlreadyInProgress, 1);

  // The first request should still proceed unaffected.
  EXPECT_CALL(*mock_sharing_service_, SharePassword)
      .WillOnce(base::test::RunOnceCallback<1>(true));
  SimulateDialogSelection(*last_dialog_credentials_[0]);
  EXPECT_TRUE(first_result.Get());

  histograms.ExpectBucketCount(
      "PasswordManager.RemoteActorCredentialSharing.Result",
      RemoteActorCredentialSharingResult::kSuccess, 1);
  histograms.ExpectBucketCount(
      "PasswordManager.RemoteActorCredentialSharing.Gemini.Result",
      RemoteActorCredentialSharingResult::kSuccess, 1);
}

TEST_F(RemoteActorCredentialSharingImplTest,
       WebContentsDestroyedWhileRequestInProgress) {
  SignIn("user@gmail.com");
  NavigateAndCommit(GURL("https://gemini.google.com"));
  content::RenderFrameHostTester::For(main_rfh())
      ->InitializeRenderFrameIfNeeded();
  CreateImpl();

  RemoteActorCredentialSharingImpl* impl =
      RemoteActorCredentialSharingImpl::GetForCurrentDocument(main_rfh());
  ASSERT_NE(impl, nullptr);

  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote;
  impl->Bind(remote.BindNewEndpointAndPassDedicatedReceiver());

  PasswordForm form;
  form.signon_realm = "https://example.com/";
  form.url = GURL("https://example.com");
  form.username_value = u"user";
  form.password_value = PasswordString(u"pass");
  form.in_store = PasswordForm::Store::kProfileStore;
  profile_store_->AddLogin(FromPasswordForm(form));

  content::RenderFrameHostTester::For(main_rfh())->SimulateUserActivation();
  base::test::TestFuture<bool> result_future;
  base::test::TestFuture<void> disconnect_future;
  remote.set_disconnect_handler(disconnect_future.GetCallback());

  base::test::TestFuture<void> dialog_shown_future;
  dialog_shown_quit_closure_ = dialog_shown_future.GetCallback();
  remote->RequestAgentAuthentication(
      /*gaia_id=*/account_info_.GetGaiaId().ToString(),
      /*domain=*/"example.com", /*task_id=*/"actor_id",
      chrome::mojom::RequestAgentAuthenticationOptions::New(),
      result_future.GetCallback());

  dialog_shown_future.Get();

  // Destroy the WebContents (and therefore the RenderFrameHost and
  // DocumentUserData) while the authentication request dialog is in flight.
  DeleteContents();

  // The remote should observe a disconnection on the pipe.
  EXPECT_TRUE(disconnect_future.Wait());
  // The callback should NOT be run when the tab is closed.
  EXPECT_FALSE(result_future.IsReady());
}

TEST_F(RemoteActorCredentialSharingImplTest, PolicyDisabled_RequestRejected) {
  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow();

  // Set the enterprise policy pref to Disabled.
  profile()->GetTestingPrefService()->SetManagedPref(
      glic::prefs::kGlicSparkPolicySettings,
      base::Value(
          std::to_underlying(glic::prefs::GlicSparkPolicyState::kDisabled)));

  base::HistogramTester histograms;
  content::RenderFrameHostTester::For(main_rfh())->SimulateUserActivation();
  base::test::TestFuture<bool> result;
  remote->RequestAgentAuthentication(
      account_info_.GetGaiaId().ToString(), "example.com", "actor_id",
      chrome::mojom::RequestAgentAuthenticationOptions::New(),
      result.GetCallback());
  EXPECT_FALSE(result.Get());
  histograms.ExpectBucketCount(
      "PasswordManager.RemoteActorCredentialSharing.Result",
      RemoteActorCredentialSharingResult::kBlockedByPolicy, 1);
  histograms.ExpectBucketCount(
      "PasswordManager.RemoteActorCredentialSharing.Gemini.Result",
      RemoteActorCredentialSharingResult::kBlockedByPolicy, 1);
}

TEST_F(RemoteActorCredentialSharingImplTest, PolicyEnabled_RequestAllowed) {
  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow();

  // Set the enterprise policy pref to Enabled.
  profile()->GetTestingPrefService()->SetManagedPref(
      glic::prefs::kGlicSparkPolicySettings,
      base::Value(
          std::to_underlying(glic::prefs::GlicSparkPolicyState::kEnabled)));

  AddTestLoginAndVerifyRequestAllowed(remote);
}

TEST_F(RemoteActorCredentialSharingImplTest,
       UnmanagedProfile_AllowedByDefault) {
  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow();

  // By default, the profile is unmanaged, and kGlicSparkPolicySettings defaults
  // to kDisabled. Unmanaged profiles should still be allowed to proceed.
  ASSERT_EQ(
      profile()->GetPrefs()->GetInteger(glic::prefs::kGlicSparkPolicySettings),
      std::to_underlying(glic::prefs::GlicSparkPolicyState::kDisabled));
  ASSERT_FALSE(profile()->GetPrefs()->IsManagedPreference(
      glic::prefs::kGlicSparkPolicySettings));

  AddTestLoginAndVerifyRequestAllowed(remote);
}

TEST_F(RemoteActorCredentialSharingImplTest,
       ManagedProfileWithoutPolicy_RequestRejected) {
  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow();

  // Mark the profile as enterprise-managed, without setting any policy pref.
  // The pref remains unmanaged at its default value (kDisabled), but because
  // the profile is managed, the request must be rejected.
  policy::ScopedManagementServiceOverrideForTesting
      scoped_management_service_override(
          policy::ManagementServiceFactory::GetForProfile(profile()),
          policy::EnterpriseManagementAuthority::CLOUD);

  base::HistogramTester histograms;
  content::RenderFrameHostTester::For(main_rfh())->SimulateUserActivation();
  base::test::TestFuture<bool> result;
  remote->RequestAgentAuthentication(
      account_info_.GetGaiaId().ToString(), "example.com", "actor_id",
      chrome::mojom::RequestAgentAuthenticationOptions::New(),
      result.GetCallback());
  EXPECT_FALSE(result.Get());
  histograms.ExpectBucketCount(
      "PasswordManager.RemoteActorCredentialSharing.Result",
      RemoteActorCredentialSharingResult::kBlockedByPolicy, 1);
  histograms.ExpectBucketCount(
      "PasswordManager.RemoteActorCredentialSharing.Gemini.Result",
      RemoteActorCredentialSharingResult::kBlockedByPolicy, 1);
}

TEST_F(RemoteActorCredentialSharingImplTest,
       SearchPolicyDisabled_RequestRejected) {
  base::test::ScopedFeatureList search_feature_list{
      features::kRemoteActorCredentialSharingSearch};
  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow(GURL("https://search.google.com"));

  // Even when GeminiSparkSettings is Enabled, disabling AIModeSettings must
  // block Search Agent credential sharing.
  profile()->GetTestingPrefService()->SetManagedPref(
      glic::prefs::kGlicSparkPolicySettings,
      base::Value(
          std::to_underlying(glic::prefs::GlicSparkPolicyState::kEnabled)));
  profile()->GetTestingPrefService()->SetManagedPref(
      omnibox::kAIModeSettings, base::Value(kAIModeDisabled));

  base::HistogramTester histograms;
  content::RenderFrameHostTester::For(main_rfh())->SimulateUserActivation();
  base::test::TestFuture<bool> result;
  remote->RequestAgentAuthentication(
      account_info_.GetGaiaId().ToString(), "example.com", "search_task_id",
      chrome::mojom::RequestAgentAuthenticationOptions::New(),
      result.GetCallback());
  EXPECT_FALSE(result.Get());
  histograms.ExpectBucketCount(
      "PasswordManager.RemoteActorCredentialSharing.Result",
      RemoteActorCredentialSharingResult::kBlockedByPolicy, 1);
}

TEST_F(RemoteActorCredentialSharingImplTest,
       SearchManagedProfileWithSparkDisabled_AllowedWhenAimAllowed) {
  base::test::ScopedFeatureList search_feature_list{
      features::kRemoteActorCredentialSharingSearch};
  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow(GURL("https://search.google.com"));

  // On an enterprise-managed profile where GeminiSparkSettings is Disabled,
  // Search Agent credential sharing must still be allowed as long as
  // AIModeSettings is Allowed.
  policy::ScopedManagementServiceOverrideForTesting
      scoped_management_service_override(
          policy::ManagementServiceFactory::GetForProfile(profile()),
          policy::EnterpriseManagementAuthority::CLOUD);
  profile()->GetTestingPrefService()->SetManagedPref(
      glic::prefs::kGlicSparkPolicySettings,
      base::Value(
          std::to_underlying(glic::prefs::GlicSparkPolicyState::kDisabled)));
  ASSERT_EQ(profile()->GetPrefs()->GetInteger(omnibox::kAIModeSettings),
            kAIModeAllowed);

  AddTestLoginAndVerifyRequestAllowed(remote);
}

TEST_F(RemoteActorCredentialSharingImplTest,
       GeminiPolicyDisabledWithAimAllowed_RequestRejected) {
  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow();

  // Gemini credential sharing must remain gated on GeminiSparkSettings even
  // when AIModeSettings is Allowed.
  profile()->GetTestingPrefService()->SetManagedPref(
      glic::prefs::kGlicSparkPolicySettings,
      base::Value(
          std::to_underlying(glic::prefs::GlicSparkPolicyState::kDisabled)));
  profile()->GetTestingPrefService()->SetManagedPref(
      omnibox::kAIModeSettings, base::Value(kAIModeAllowed));

  base::HistogramTester histograms;
  content::RenderFrameHostTester::For(main_rfh())->SimulateUserActivation();
  base::test::TestFuture<bool> result;
  remote->RequestAgentAuthentication(
      account_info_.GetGaiaId().ToString(), "example.com", "actor_id",
      chrome::mojom::RequestAgentAuthenticationOptions::New(),
      result.GetCallback());
  EXPECT_FALSE(result.Get());
  histograms.ExpectBucketCount(
      "PasswordManager.RemoteActorCredentialSharing.Result",
      RemoteActorCredentialSharingResult::kBlockedByPolicy, 1);
}

TEST_F(RemoteActorCredentialSharingImplTest,
       GeminiPolicyEnabledWithAimDisabled_RequestAllowed) {
  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow();

  // Gemini credential sharing must be allowed when GeminiSparkSettings is
  // Enabled even if AIModeSettings is Disabled.
  profile()->GetTestingPrefService()->SetManagedPref(
      glic::prefs::kGlicSparkPolicySettings,
      base::Value(
          std::to_underlying(glic::prefs::GlicSparkPolicyState::kEnabled)));
  profile()->GetTestingPrefService()->SetManagedPref(
      omnibox::kAIModeSettings, base::Value(kAIModeDisabled));

  AddTestLoginAndVerifyRequestAllowed(remote);
}

TEST_F(RemoteActorCredentialSharingImplTest,
       GeminiOriginPlumbsGeminiBrandingAndAgentParameters) {
  base::HistogramTester histograms;
  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow();
  SetSyncActive(true);

  PasswordForm form;
  form.signon_realm = "https://example.com/";
  form.url = GURL("https://example.com");
  form.username_value = u"user";
  form.password_value = PasswordString(u"pass");
  form.in_store = PasswordForm::Store::kProfileStore;
  profile_store_->AddLogin(FromPasswordForm(form));

  content::RenderFrameHostTester::For(main_rfh())->SimulateUserActivation();
  base::test::TestFuture<bool> result;
  base::test::TestFuture<void> dialog_shown_future;
  dialog_shown_quit_closure_ = dialog_shown_future.GetCallback();
  remote->RequestAgentAuthentication(
      account_info_.GetGaiaId().ToString(), "example.com", "actor_id",
      chrome::mojom::RequestAgentAuthenticationOptions::New(),
      result.GetCallback());
  dialog_shown_future.Get();

  ASSERT_NE(last_dialog_controller_, nullptr);
  EXPECT_EQ(last_dialog_controller_->GetActorType(), RemoteActorType::kGemini);
  EXPECT_EQ(last_dialog_controller_->GetTitle(),
            u"Allow Gemini to sign in to example.com for you?");
  EXPECT_EQ(last_dialog_controller_->GetLearnMoreUrl(),
            GURL("https://support.google.com/gemini?p=lm_gpm_data"));
  EXPECT_TRUE(last_dialog_controller_->GetActorIconUrl().is_empty());

  RemoteActorCredentialSharingService::ShareParameters captured_params;
  EXPECT_CALL(*mock_sharing_service_, SharePassword)
      .WillOnce(testing::DoAll(testing::SaveArg<0>(&captured_params),
                               base::test::RunOnceCallback<1>(true)));
  SimulateDialogSelection(*last_dialog_credentials_[0]);
  EXPECT_TRUE(result.Get());
  EXPECT_EQ(captured_params.actor_oauth_client_id,
            "320695880279-gnq6the97ga85scn208u5jctnk82qelk."
            "apps.googleusercontent.com");
  EXPECT_EQ(captured_params.task_namespace_id, 30);
  histograms.ExpectUniqueSample(
      "PasswordManager.RemoteActorCredentialSharing.Result",
      RemoteActorCredentialSharingResult::kSuccess, 1);
  histograms.ExpectUniqueSample(
      "PasswordManager.RemoteActorCredentialSharing.Gemini.Result",
      RemoteActorCredentialSharingResult::kSuccess, 1);
  histograms.ExpectTotalCount(
      "PasswordManager.RemoteActorCredentialSharing.Search.Result", 0);
}

TEST_F(RemoteActorCredentialSharingImplTest,
       SearchOriginPlumbsSearchBrandingAndAgentParameters) {
  base::test::ScopedFeatureList search_feature_list{
      features::kRemoteActorCredentialSharingSearch};
  base::HistogramTester histograms;
  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow(GURL("https://search.google.com"));
  SetSyncActive(true);

  PasswordForm form;
  form.signon_realm = "https://example.com/";
  form.url = GURL("https://example.com");
  form.username_value = u"user";
  form.password_value = PasswordString(u"pass");
  form.in_store = PasswordForm::Store::kProfileStore;
  profile_store_->AddLogin(FromPasswordForm(form));

  content::RenderFrameHostTester::For(main_rfh())->SimulateUserActivation();
  base::test::TestFuture<bool> result;
  base::test::TestFuture<void> dialog_shown_future;
  dialog_shown_quit_closure_ = dialog_shown_future.GetCallback();
  remote->RequestAgentAuthentication(
      account_info_.GetGaiaId().ToString(), "example.com", "search_task_id",
      chrome::mojom::RequestAgentAuthenticationOptions::New(),
      result.GetCallback());
  dialog_shown_future.Get();

  ASSERT_NE(last_dialog_controller_, nullptr);
  EXPECT_EQ(last_dialog_controller_->GetActorType(), RemoteActorType::kSearch);
  EXPECT_EQ(last_dialog_controller_->GetTitle(),
            u"Allow Search Agent to sign in to example.com for you?");
  EXPECT_EQ(last_dialog_controller_->GetSubtitle(),
            u"Search Agent can use Google Password Manager to sign in for you. "
            u"Learn how Search Agent handles your data");
  EXPECT_EQ(last_dialog_controller_->GetLearnMoreUrl(),
            GURL("https://g.co/privacypolicy"));
  EXPECT_TRUE(last_dialog_controller_->GetActorIconUrl().is_empty());

  RemoteActorCredentialSharingService::ShareParameters captured_params;
  EXPECT_CALL(*mock_sharing_service_, SharePassword)
      .WillOnce(testing::DoAll(testing::SaveArg<0>(&captured_params),
                               base::test::RunOnceCallback<1>(true)));
  SimulateDialogSelection(*last_dialog_credentials_[0]);
  EXPECT_TRUE(result.Get());
  EXPECT_EQ(captured_params.actor_oauth_client_id,
            "240392999166-p989rucds3hg2lidtif5huititvl4ln1."
            "apps.googleusercontent.com");
  EXPECT_EQ(captured_params.task_namespace_id, 41);
  histograms.ExpectUniqueSample(
      "PasswordManager.RemoteActorCredentialSharing.Result",
      RemoteActorCredentialSharingResult::kSuccess, 1);
  histograms.ExpectUniqueSample(
      "PasswordManager.RemoteActorCredentialSharing.Search.Result",
      RemoteActorCredentialSharingResult::kSuccess, 1);
  histograms.ExpectTotalCount(
      "PasswordManager.RemoteActorCredentialSharing.Gemini.Result", 0);
}

TEST_F(RemoteActorCredentialSharingImplTest,
       DisallowedOriginLogsOtherErrorAndReturnsFalse) {
  base::HistogramTester histograms;
  mojo::AssociatedRemote<chrome::mojom::RemoteActorCredentialSharing> remote =
      SetUpAndBindFlow(GURL("https://example.com"));
  content::RenderFrameHostTester::For(main_rfh())->SimulateUserActivation();
  base::test::TestFuture<bool> result;
  remote->RequestAgentAuthentication(
      account_info_.GetGaiaId().ToString(), "example.com", "actor_id",
      chrome::mojom::RequestAgentAuthenticationOptions::New(),
      result.GetCallback());
  EXPECT_FALSE(result.Get());
  histograms.ExpectUniqueSample(
      "PasswordManager.RemoteActorCredentialSharing.Result",
      RemoteActorCredentialSharingResult::kOtherError, 1);
  histograms.ExpectTotalCount(
      "PasswordManager.RemoteActorCredentialSharing.Gemini.Result", 0);
  histograms.ExpectTotalCount(
      "PasswordManager.RemoteActorCredentialSharing.Search.Result", 0);
}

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
      MakeSaveOptions(gaia, "http://example.com", u"alice", u"secret123"),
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

}  // namespace password_manager
