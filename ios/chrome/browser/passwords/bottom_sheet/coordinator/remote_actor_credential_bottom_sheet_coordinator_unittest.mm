// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/passwords/bottom_sheet/coordinator/remote_actor_credential_bottom_sheet_coordinator.h"

#import <UIKit/UIKit.h>

#import <memory>
#import <string>
#import <string_view>
#import <utility>
#import <vector>

#import "base/apple/foundation_util.h"
#import "base/functional/bind.h"
#import "base/functional/callback.h"
#import "base/memory/raw_ptr.h"
#import "base/run_loop.h"
#import "base/strings/utf_string_conversions.h"
#import "base/test/ios/wait_util.h"
#import "base/test/run_until.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/test_future.h"
#import "components/keyed_service/core/service_access_type.h"
#import "components/password_manager/core/browser/password_form.h"
#import "components/password_manager/core/browser/password_manager_test_utils.h"
#import "components/password_manager/core/browser/password_store/password_form_converters.h"
#import "components/password_manager/core/browser/password_store/password_store_interface.h"
#import "components/password_manager/core/browser/password_store/test_password_store.h"
#import "components/password_manager/core/browser/password_string.h"
#import "components/password_manager/core/browser/remote_actor/remote_actor_credential_sharing_result.h"
#import "components/password_manager/core/common/remote_actor/remote_actor_features.h"
#import "components/signin/public/base/signin_metrics.h"
#import "components/strings/grit/components_strings.h"
#import "google_apis/gaia/gaia_id.h"
#import "ios/chrome/browser/device_reauth/model/fake_reauthentication_service_util.h"
#import "ios/chrome/browser/device_reauth/model/reauthentication_service_factory.h"
#import "ios/chrome/browser/favicon/model/ios_chrome_favicon_loader_factory.h"
#import "ios/chrome/browser/favicon/model/test_favicon_loader.h"
#import "ios/chrome/browser/passwords/bottom_sheet/ui/remote_actor_credential_bottom_sheet_view_controller.h"
#import "ios/chrome/browser/passwords/model/ios_chrome_account_password_store_factory.h"
#import "ios/chrome/browser/passwords/model/ios_chrome_profile_password_store_factory.h"
#import "ios/chrome/browser/passwords/model/remote_actor/ios_chrome_remote_actor_credential_sharing_service_factory.h"
#import "ios/chrome/browser/passwords/model/remote_actor/proto/remote_actor_password_upload_request.pb.h"
#import "ios/chrome/browser/passwords/model/remote_actor/test/fake_remote_actor_credential_sharing_service.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_manager_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/signin/model/fake_system_identity.h"
#import "ios/chrome/browser/signin/model/fake_system_identity_manager.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/sync/model/test_sync_service_utils.h"
#import "ios/chrome/common/string_util.h"
#import "ios/chrome/common/ui/confirmation_alert/confirmation_alert_action_handler.h"
#import "ios/chrome/common/ui/confirmation_alert/constants.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/app/uikit_test_util.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/chrome/test/scoped_key_window.h"
#import "ios/web/public/test/fakes/fake_web_client.h"
#import "ios/web/public/test/scoped_testing_web_client.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "ui/base/l10n/l10n_util.h"
#import "ui/base/l10n/l10n_util_mac.h"
#import "url/gurl.h"

namespace {

using password_manager::RemoteActorCredentialSharingResult;

constexpr char kRequestDomain[] = "example.com";
constexpr char kRequestSignonRealm[] = "https://example.com/";
constexpr char kTaskId[] = "task-123";
// Credential provided by the remote actor in `new_credential_options`.
constexpr char kProvidedUsername[] = "new_user@example.com";
constexpr char kProvidedPassword[] = "new_secret";

}  // namespace

// Tests for `RemoteActorCredentialBottomSheetCoordinator`.
class RemoteActorCredentialBottomSheetCoordinatorTest : public PlatformTest {
 protected:
  RemoteActorCredentialBottomSheetCoordinatorTest()
      : scoped_web_client_(std::make_unique<web::FakeWebClient>()) {}

  void SetUp() override {
    PlatformTest::SetUp();

    animations_were_enabled_ = [UIView areAnimationsEnabled];
    [UIView setAnimationsEnabled:NO];

    TestProfileIOS::Builder builder;
    // The fake reauthentication module can't attempt reauthentication by
    // default, so credentials are shared without a prompt.
    builder.AddTestingFactory(ReauthenticationServiceFactory::GetInstance(),
                              base::BindOnce(&CreateFakeReauthService));
    builder.AddTestingFactory(
        IOSChromeFaviconLoaderFactory::GetInstance(),
        base::BindOnce(
            [](ProfileIOS& profile) -> std::unique_ptr<KeyedService> {
              return std::make_unique<TestFaviconLoader>();
            }));
    builder.AddTestingFactory(
        AuthenticationServiceFactory::GetInstance(),
        AuthenticationServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindOnce(&CreateTestSyncService));
    builder.AddTestingFactory(
        IOSChromeProfilePasswordStoreFactory::GetInstance(),
        base::BindOnce(&password_manager::BuildPasswordStoreWithArgs<
                           password_manager::TestPasswordStore,
                           password_manager::IsAccountStore>,
                       password_manager::kProfileStore));
    builder.AddTestingFactory(
        IOSChromeAccountPasswordStoreFactory::GetInstance(),
        base::BindOnce(&password_manager::BuildPasswordStoreWithArgs<
                           password_manager::TestPasswordStore,
                           password_manager::IsAccountStore>,
                       password_manager::kAccountStore));
    auto fake_sharing_service =
        std::make_unique<FakeRemoteActorCredentialSharingService>();
    fake_sharing_service_ = fake_sharing_service.get();
    builder.AddTestingFactory(
        IOSChromeRemoteActorCredentialSharingServiceFactory::GetInstance(),
        base::BindOnce(
            [](std::unique_ptr<FakeRemoteActorCredentialSharingService> service,
               ProfileIOS& profile) -> std::unique_ptr<KeyedService> {
              return service;
            },
            std::move(fake_sharing_service)));

    profile_ = profile_manager_.AddProfileWithBuilder(std::move(builder));

    FakeSystemIdentity* identity = [FakeSystemIdentity fakeIdentity1];
    FakeSystemIdentityManager::FromSystemIdentityManager(
        GetApplicationContext()->GetSystemIdentityManager())
        ->AddIdentity(identity);
    AuthenticationServiceFactory::GetForProfile(profile_)->SignIn(
        identity, signin_metrics::AccessPoint::kStartPage);
    gaia_id_ = identity.gaiaId.ToString();

    browser_ = std::make_unique<TestBrowser>(profile_.get());

    mock_scene_handler_ = OCMProtocolMock(@protocol(SceneCommands));
    [browser_->GetCommandDispatcher()
        startDispatchingToTarget:mock_scene_handler_
                     forProtocol:@protocol(SceneCommands)];

    base_view_controller_ = scoped_key_window_.Get().rootViewController;
  }

  void TearDown() override {
    [coordinator_ stop];
    coordinator_ = nil;
    if (base_view_controller_.presentedViewController ||
        base_view_controller_.transitionCoordinator) {
      EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
          base::test::ios::kWaitForUIElementTimeout, ^bool {
            return base_view_controller_.presentedViewController == nil &&
                   base_view_controller_.transitionCoordinator == nil;
          }));
    }
    base::RunLoop().RunUntilIdle();
    fake_sharing_service_ = nullptr;
    base_view_controller_ = nil;
    browser_.reset();
    profile_ = nullptr;
    [UIView setAnimationsEnabled:animations_were_enabled_];
    PlatformTest::TearDown();
  }

  // Returns a request for the signed-in identity targeting `kRequestDomain`
  // with `kTaskId` and no `new_credential_options`.
  remote_actor::proto::RemoteActorPasswordUploadRequest MakeRequest() const {
    remote_actor::proto::RemoteActorPasswordUploadRequest request;
    request.set_gaia_id(gaia_id_);
    request.set_domain(kRequestDomain);
    request.set_task_id(kTaskId);
    return request;
  }

  // Returns the account password store, which the sharing flow uses since
  // account storage is active for the signed-in identity.
  scoped_refptr<password_manager::PasswordStoreInterface> GetAccountStore()
      const {
    return IOSChromeAccountPasswordStoreFactory::GetForProfile(
        profile_.get(), ServiceAccessType::EXPLICIT_ACCESS);
  }

  // Adds a credential to the account password store for `kRequestSignonRealm`.
  void AddAccountCredential(std::u16string username, std::u16string password) {
    password_manager::PasswordForm saved_form;
    saved_form.url = GURL(kRequestSignonRealm);
    saved_form.signon_realm = kRequestSignonRealm;
    saved_form.username_value = std::move(username);
    saved_form.password_value =
        password_manager::PasswordString(std::move(password));
    base::test::TestFuture<void> added_future;
    GetAccountStore()->AddLogin(password_manager::FromPasswordForm(saved_form),
                                added_future.GetCallback());
    ASSERT_TRUE(added_future.Wait());
  }

  // Waits for any active presentation transition on `base_view_controller_`.
  void WaitForPresentationTransition() {
    ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
        base::test::ios::kWaitForUIElementTimeout, ^bool {
          return base_view_controller_.presentedViewController != nil &&
                 base_view_controller_.transitionCoordinator == nil;
        }));
  }

  // Creates and starts `coordinator_` for `request`, forwarding its result to
  // `result_future_`.
  void StartCoordinator(
      remote_actor::proto::RemoteActorPasswordUploadRequest request) {
    base::RepeatingCallback<void(RemoteActorCredentialSharingResult)>
        result_callback = result_future_.GetRepeatingCallback();
    coordinator_ = [[RemoteActorCredentialBottomSheetCoordinator alloc]
        initWithBaseViewController:base_view_controller_
                           browser:browser_.get()
                           request:std::move(request)
                        completion:^(
                            RemoteActorCredentialSharingResult result) {
                          result_callback.Run(result);
                        }];
    [coordinator_ start];
  }

  web::WebTaskEnvironment task_environment_;
  web::ScopedTestingWebClient scoped_web_client_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  TestProfileManagerIOS profile_manager_;
  raw_ptr<TestProfileIOS> profile_ = nullptr;
  std::unique_ptr<TestBrowser> browser_;
  raw_ptr<FakeRemoteActorCredentialSharingService> fake_sharing_service_ =
      nullptr;
  std::string gaia_id_;
  id<SceneCommands> mock_scene_handler_;
  ScopedKeyWindow scoped_key_window_;
  UIViewController* base_view_controller_;
  RemoteActorCredentialBottomSheetCoordinator* coordinator_;
  base::test::TestFuture<RemoteActorCredentialSharingResult> result_future_;
  bool animations_were_enabled_ = true;
};

// Tests that starting the coordinator without `new_credential_options` presents
// the credential selection bottom sheet.
TEST_F(RemoteActorCredentialBottomSheetCoordinatorTest,
       PresentsBottomSheetWhenNewCredentialOptionsOmitted) {
  // Without a saved credential the flow can finish right away (see
  // `kRemoteActorCredentialSharingNoPasswordsUI`), so save one to keep the
  // sheet waiting for a selection.
  password_manager::PasswordForm saved_form;
  saved_form.url = GURL(kRequestSignonRealm);
  saved_form.signon_realm = kRequestSignonRealm;
  saved_form.username_value = u"saved_user@example.com";
  saved_form.password_value = password_manager::PasswordString(u"saved_secret");
  base::test::TestFuture<void> added_future;
  GetAccountStore()->AddLogin(password_manager::FromPasswordForm(saved_form),
                              added_future.GetCallback());
  ASSERT_TRUE(added_future.Wait());

  StartCoordinator(MakeRequest());
  if (base_view_controller_.transitionCoordinator) {
    ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
        base::test::ios::kWaitForUIElementTimeout, ^bool {
          return base_view_controller_.transitionCoordinator == nil;
        }));
  }
  base::RunLoop().RunUntilIdle();

  EXPECT_TRUE([base_view_controller_.presentedViewController
      isKindOfClass:[RemoteActorCredentialBottomSheetViewController class]]);

  [coordinator_ stop];
  coordinator_ = nil;
  ASSERT_TRUE(result_future_.Wait());
  EXPECT_EQ(result_future_.Get(),
            RemoteActorCredentialSharingResult::kUserCancelledDialog);
}

// Tests that starting the coordinator with `new_credential_options` skips
// presenting the bottom sheet, saves the credential, and completes with
// `kSuccess`.
TEST_F(RemoteActorCredentialBottomSheetCoordinatorTest,
       SkipsBottomSheetAndSharesDirectlyWhenNewCredentialOptionsProvided) {
  base::test::ScopedFeatureList scoped_feature_list(
      {password_manager::features::
           kRemoteActorCredentialSharingSaveNewCredential,
       password_manager::features::
           kRemoteActorCredentialSharingUploadNewCredential});
  remote_actor::proto::RemoteActorPasswordUploadRequest request = MakeRequest();
  request.mutable_new_credential_options()->set_username(kProvidedUsername);
  request.mutable_new_credential_options()->set_password(kProvidedPassword);
  StartCoordinator(std::move(request));

  ASSERT_TRUE(fake_sharing_service_->WaitForSharePassword());
  EXPECT_EQ(base_view_controller_.presentedViewController, nil);
  ASSERT_TRUE(fake_sharing_service_->last_params().has_value());
  EXPECT_EQ(
      fake_sharing_service_->last_params()->password_data.username_value(),
      kProvidedUsername);
  EXPECT_EQ(
      fake_sharing_service_->last_params()->password_data.password_value(),
      kProvidedPassword);

  fake_sharing_service_->CompleteShare(/*success=*/true);
  ASSERT_TRUE(result_future_.Wait());
  EXPECT_EQ(result_future_.Get(), RemoteActorCredentialSharingResult::kSuccess);

  password_manager::TestPasswordStore::PasswordMap account_logins =
      password_manager::GetAllLoginsSync(GetAccountStore().get());
  ASSERT_EQ(account_logins.size(), 1u);
  ASSERT_TRUE(account_logins.contains(kRequestSignonRealm));
  const std::vector<password_manager::PasswordForm>& forms =
      account_logins.at(kRequestSignonRealm);
  ASSERT_EQ(forms.size(), 1u);
  EXPECT_EQ(base::UTF16ToUTF8(forms[0].username_value), kProvidedUsername);
  EXPECT_EQ(base::UTF16ToUTF8(forms[0].password_value.value()),
            kProvidedPassword);
}

// Tests that when `user_has_already_consented` is true and only one credential
// matches, the coordinator presents the bottom sheet and shares the credential
// automatically without waiting for user confirmation.
TEST_F(RemoteActorCredentialBottomSheetCoordinatorTest,
       PresentsBottomSheetAndAutoSharesWhenUserHasAlreadyConsented) {
  base::test::ScopedFeatureList scoped_feature_list(
      password_manager::features::
          kRemoteActorCredentialSharingAlreadyConsented);
  AddAccountCredential(u"saved_user@example.com", u"saved_secret");

  remote_actor::proto::RemoteActorPasswordUploadRequest request = MakeRequest();
  request.mutable_existing_credential_options()->set_user_has_already_consented(
      true);
  StartCoordinator(std::move(request));

  ASSERT_TRUE(fake_sharing_service_->WaitForSharePassword());
  WaitForPresentationTransition();
  ASSERT_TRUE([base_view_controller_.presentedViewController
      isKindOfClass:[RemoteActorCredentialBottomSheetViewController class]]);
  RemoteActorCredentialBottomSheetViewController* bottom_sheet =
      base::apple::ObjCCastStrict<
          RemoteActorCredentialBottomSheetViewController>(
          base_view_controller_.presentedViewController);
  EXPECT_NSEQ(
      bottom_sheet.titleLabel.text,
      l10n_util::GetNSString(IDS_IOS_PASSWORD_SHARING_STATUS_PROGRESS_TITLE));
  EXPECT_FALSE(bottom_sheet.subtitleString);
  UITextView* subtitle_view = chrome_test_util::FindViewById<UITextView>(
      bottom_sheet.view, kConfirmationAlertSubtitleAccessibilityIdentifier);
  EXPECT_TRUE(!subtitle_view || subtitle_view.hidden);
  ASSERT_TRUE(fake_sharing_service_->last_params().has_value());
  EXPECT_EQ(
      fake_sharing_service_->last_params()->password_data.username_value(),
      "saved_user@example.com");

  fake_sharing_service_->CompleteShare(/*success=*/true);
  [coordinator_ stop];
  coordinator_ = nil;
  ASSERT_TRUE(result_future_.Wait());
  EXPECT_EQ(result_future_.Get(), RemoteActorCredentialSharingResult::kSuccess);
}

// Tests that when the `kRemoteActorCredentialSharingAlreadyConsented` kill
// switch is disabled, `user_has_already_consented` is ignored and the
// coordinator waits for manual confirmation without auto-sharing.
TEST_F(RemoteActorCredentialBottomSheetCoordinatorTest,
       PresentsBottomSheetWithoutAutoSharingWhenKillSwitchDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      password_manager::features::
          kRemoteActorCredentialSharingAlreadyConsented);
  AddAccountCredential(u"saved_user@example.com", u"saved_secret");

  remote_actor::proto::RemoteActorPasswordUploadRequest request = MakeRequest();
  request.mutable_existing_credential_options()->set_user_has_already_consented(
      true);
  StartCoordinator(std::move(request));

  WaitForPresentationTransition();
  ASSERT_TRUE([base_view_controller_.presentedViewController
      isKindOfClass:[RemoteActorCredentialBottomSheetViewController class]]);
  RemoteActorCredentialBottomSheetViewController* bottom_sheet =
      base::apple::ObjCCastStrict<
          RemoteActorCredentialBottomSheetViewController>(
          base_view_controller_.presentedViewController);
  // Wait for the password store query to finish and enable manual confirmation
  // rather than auto-sharing.
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return bottom_sheet.primaryActionButton.enabled; }));
  EXPECT_NSEQ(bottom_sheet.titleLabel.text,
              l10n_util::GetNSStringF(
                  IDS_REMOTE_ACTOR_SHARING_DIALOG_TITLE,
                  l10n_util::GetStringUTF16(IDS_REMOTE_ACTOR_GEMINI_NAME),
                  base::UTF8ToUTF16(std::string_view(kRequestDomain))));
  NSString* expected_subtitle =
      ParseStringWithLinks(
          l10n_util::GetNSStringF(
              IDS_REMOTE_ACTOR_SHARING_DIALOG_SUBTITLE, u"BEGIN_LINK",
              u"END_LINK",
              l10n_util::GetStringUTF16(IDS_REMOTE_ACTOR_GEMINI_NAME)))
          .string;
  EXPECT_NSEQ(bottom_sheet.subtitleString, expected_subtitle);
  UITextView* subtitle_view = chrome_test_util::FindViewById<UITextView>(
      bottom_sheet.view, kConfirmationAlertSubtitleAccessibilityIdentifier);
  ASSERT_TRUE(subtitle_view);
  EXPECT_FALSE(subtitle_view.hidden);
  EXPECT_FALSE(fake_sharing_service_->HasPendingShare());

  [coordinator_ stop];
  coordinator_ = nil;
  ASSERT_TRUE(result_future_.Wait());
  EXPECT_EQ(result_future_.Get(),
            RemoteActorCredentialSharingResult::kUserCancelledDialog);
}

// Tests that when `kRemoteActorCredentialSharingUploadNewCredential` is
// disabled, starting the coordinator with `new_credential_options` saves the
// credential to the password store without presenting UI or calling
// `SharePassword`.
TEST_F(RemoteActorCredentialBottomSheetCoordinatorTest,
       SavesWithoutSharingWhenUploadNewCredentialFlagDisabled) {
  base::test::ScopedFeatureList scoped_feature_list(
      {password_manager::features::
           kRemoteActorCredentialSharingSaveNewCredential},
      {password_manager::features::
           kRemoteActorCredentialSharingUploadNewCredential});

  remote_actor::proto::RemoteActorPasswordUploadRequest request = MakeRequest();
  request.mutable_new_credential_options()->set_username(kProvidedUsername);
  request.mutable_new_credential_options()->set_password(kProvidedPassword);
  StartCoordinator(std::move(request));

  ASSERT_TRUE(result_future_.Wait());
  EXPECT_EQ(result_future_.Get(), RemoteActorCredentialSharingResult::kSuccess);
  EXPECT_EQ(base_view_controller_.presentedViewController, nil);
  EXPECT_FALSE(fake_sharing_service_->HasPendingShare());
  EXPECT_FALSE(fake_sharing_service_->last_params().has_value());

  password_manager::TestPasswordStore::PasswordMap account_logins =
      password_manager::GetAllLoginsSync(GetAccountStore().get());
  ASSERT_EQ(account_logins.size(), 1u);
  ASSERT_TRUE(account_logins.contains(kRequestSignonRealm));
  const std::vector<password_manager::PasswordForm>& forms =
      account_logins.at(kRequestSignonRealm);
  ASSERT_EQ(forms.size(), 1u);
  EXPECT_EQ(base::UTF16ToUTF8(forms[0].username_value), kProvidedUsername);
  EXPECT_EQ(base::UTF16ToUTF8(forms[0].password_value.value()),
            kProvidedPassword);
}

// Tests that starting the coordinator presents the credential selection bottom
// sheet and completes sharing the selected credential even when there is no
// active `WebState` in the browser.
TEST_F(RemoteActorCredentialBottomSheetCoordinatorTest,
       PresentsBottomSheetAndSharesWithoutActiveWebState) {
  ASSERT_EQ(browser_->GetWebStateList()->GetActiveWebState(), nullptr);

  AddAccountCredential(u"saved_user@example.com", u"saved_secret");

  StartCoordinator(MakeRequest());
  WaitForPresentationTransition();
  ASSERT_TRUE([base_view_controller_.presentedViewController
      isKindOfClass:[RemoteActorCredentialBottomSheetViewController class]]);
  RemoteActorCredentialBottomSheetViewController* bottom_sheet =
      base::apple::ObjCCastStrict<
          RemoteActorCredentialBottomSheetViewController>(
          base_view_controller_.presentedViewController);
  ASSERT_TRUE(base::test::RunUntil([&] {
    return bottom_sheet.primaryActionButton.enabled || result_future_.IsReady();
  }));

  EXPECT_FALSE(result_future_.IsReady());
  EXPECT_TRUE(bottom_sheet.primaryActionButton.enabled);

  [bottom_sheet.actionHandler confirmationAlertPrimaryAction];
  ASSERT_TRUE(fake_sharing_service_->WaitForSharePassword());
  ASSERT_TRUE(fake_sharing_service_->last_params().has_value());
  EXPECT_EQ(
      fake_sharing_service_->last_params()->password_data.username_value(),
      "saved_user@example.com");

  fake_sharing_service_->CompleteShare(/*success=*/true);
  [coordinator_ stop];
  coordinator_ = nil;
  ASSERT_TRUE(result_future_.Wait());
  EXPECT_EQ(result_future_.Get(), RemoteActorCredentialSharingResult::kSuccess);
}
