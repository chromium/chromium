// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/authentication/account_menu/coordinator/account_menu_coordinator.h"

#import "base/check.h"
#import "base/memory/raw_ptr.h"
#import "components/sync/test/mock_sync_service.h"
#import "components/test/ios/test_utils.h"
#import "ios/chrome/browser/authentication/account_menu/coordinator/account_menu_mediator.h"
#import "ios/chrome/browser/authentication/account_menu/coordinator/account_menu_mediator_delegate.h"
#import "ios/chrome/browser/authentication/account_menu/public/account_menu_constants.h"
#import "ios/chrome/browser/authentication/account_menu/ui/account_menu_view_controller.h"
#import "ios/chrome/browser/authentication/signin/reauth/coordinator/signin_reauth_coordinator.h"
#import "ios/chrome/browser/settings/manage_sync/public/sync_error_settings_command_handler.h"
#import "ios/chrome/browser/settings/ui_bundled/sync/sync_encryption_passphrase_table_view_controller.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/test/fake_scene_state.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/browser/browser_provider_interface.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_manager_ios.h"
#import "ios/chrome/browser/shared/public/commands/browser_coordinator_commands.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/help_commands.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/commands/settings_commands.h"
#import "ios/chrome/browser/shared/public/commands/show_signin_command.h"
#import "ios/chrome/browser/shared/public/commands/snackbar_commands.h"
#import "ios/chrome/browser/shared/public/snackbar/snackbar_message.h"
#import "ios/chrome/browser/shared/public/snackbar/snackbar_message_action.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/signin/model/fake_system_identity.h"
#import "ios/chrome/browser/signin/model/fake_system_identity_manager.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/l10n/l10n_util.h"
#import "url/gurl.h"

namespace {

const FakeSystemIdentity* kPrimaryIdentity = [FakeSystemIdentity fakeIdentity1];
const FakeSystemIdentity* kSecondaryIdentity =
    [FakeSystemIdentity fakeIdentity2];
const FakeSystemIdentity* kManagedIdentity =
    [FakeSystemIdentity fakeManagedIdentity];

}  // namespace

class AccountMenuCoordinatorTest : public PlatformTest {
 public:
  AccountMenuCoordinatorTest() = default;

  void SetUp() override {
    PlatformTest::SetUp();

    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        AuthenticationServiceFactory::GetInstance(),
        AuthenticationServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(
        SyncServiceFactory::GetInstance(),
        base::BindOnce(&std::make_unique<syncer::MockSyncService>));
    profile_ = profile_manager_.AddProfileWithBuilder(std::move(builder));
    scene_state_ = [[FakeSceneState alloc] initWithProfile:profile_.get()];
    Browser* browser = scene_state_.browserProviderInterface.currentBrowser;

    ON_CALL(*GetMockSyncService(), GetTypesWithUnsyncedData)
        .WillByDefault(
            [](syncer::DataTypeSet,
               base::OnceCallback<void(
                   absl::flat_hash_map<syncer::DataType, size_t>)> callback) {
              std::move(callback).Run({});
            });

    presentation_delegate_ = OCMStrictProtocolMock(@protocol(
        SyncEncryptionPassphraseTableViewControllerPresentationDelegate));
    mock_scene_handler_ = OCMStrictProtocolMock(@protocol(SceneCommands));
    mock_snackbar_commands_handler_ =
        OCMStrictProtocolMock(@protocol(SnackbarCommands));
    mock_help_commands_handler_ =
        OCMStrictProtocolMock(@protocol(HelpCommands));
    mock_settings_commands_handler_ =
        OCMStrictProtocolMock(@protocol(SettingsCommands));
    mock_browser_coordinator_commands_handler_ =
        OCMStrictProtocolMock(@protocol(BrowserCoordinatorCommands));
    CommandDispatcher* dispatcher = browser->GetCommandDispatcher();
    [dispatcher startDispatchingToTarget:mock_scene_handler_
                             forProtocol:@protocol(SceneCommands)];
    [dispatcher startDispatchingToTarget:mock_snackbar_commands_handler_
                             forProtocol:@protocol(SnackbarCommands)];
    [dispatcher startDispatchingToTarget:mock_help_commands_handler_
                             forProtocol:@protocol(HelpCommands)];
    [dispatcher startDispatchingToTarget:mock_settings_commands_handler_
                             forProtocol:@protocol(SettingsCommands)];
    [dispatcher
        startDispatchingToTarget:mock_browser_coordinator_commands_handler_
                     forProtocol:@protocol(BrowserCoordinatorCommands)];

    fake_system_identity_manager_ =
        FakeSystemIdentityManager::FromSystemIdentityManager(
            GetApplicationContext()->GetSystemIdentityManager());

    SigninWithPrimaryIdentity();
    AddSecondaryIdentity();

    StartCoordinator(AccountMenuAccessPoint::kNewTabPage, GURL());
  }

  void TearDown() override {
    VerifyMock();
    @autoreleasepool {
      [coordinator_ stop];
      [scene_state_ shutdown];
      coordinator_ = nil;
      delegate_ = nil;
      sync_error_handler_ = nil;
      [(id)view_controller_ stopMocking];
      view_controller_ = nil;
      [(id)mediator_ stopMocking];
      mediator_ = nil;
      scene_state_ = nil;
    }
    PlatformTest::TearDown();
  }

  AuthenticationService* authentication_service() {
    return AuthenticationServiceFactory::GetForProfile(profile_.get());
  }

 protected:
  void VerifyMock() {
    EXPECT_OCMOCK_VERIFY((id)presentation_delegate_);
    EXPECT_OCMOCK_VERIFY((id)mediator_);
    EXPECT_OCMOCK_VERIFY((id)view_controller_);
    EXPECT_OCMOCK_VERIFY((id)mock_scene_handler_);
    EXPECT_OCMOCK_VERIFY((id)mock_browser_coordinator_commands_handler_);
    EXPECT_OCMOCK_VERIFY((id)mock_settings_commands_handler_);
    EXPECT_OCMOCK_VERIFY((id)mock_snackbar_commands_handler_);
    EXPECT_OCMOCK_VERIFY((id)mock_help_commands_handler_);
  }

  // Asserts that the coordinator is still open and request it to be closed.
  void AssertOpenAndStop() {
    OCMExpect(view_controller_.dataSource = nil);
    OCMExpect(mediator_.consumer = nil);
    OCMExpect(view_controller_.mutator = nil);
    Stop();
  }

  // Starts `coordinator_` with `access_point` and `url`, mocking the view
  // controller and mediator beforehand and capturing `delegate_` and
  // `sync_error_handler_`.
  void StartCoordinator(AccountMenuAccessPoint access_point, const GURL& url) {
    CHECK(!coordinator_);
    CHECK(!view_controller_);
    CHECK(!mediator_);
    Browser* browser = scene_state_.browserProviderInterface.currentBrowser;
    BOOL hide_ellipsis_menu = access_point == AccountMenuAccessPoint::kWeb;
    AccountMenuViewController* real_view_controller =
        [[AccountMenuViewController alloc]
            initWithHideEllipsisMenu:hide_ellipsis_menu];
    view_controller_ = OCMPartialMock(real_view_controller);
    OCMStub(OCMClassMethod([(id)view_controller_ alloc]))
        .andReturn(real_view_controller);
    OCMStub([view_controller_ initWithHideEllipsisMenu:hide_ellipsis_menu])
        .andReturn(real_view_controller);
    UIView* view = [[UIView alloc] init];
    OCMStub([view_controller_ view]).andReturn(view);

    id mediator_class_mock = OCMStrictClassMock([AccountMenuMediator class]);
    mediator_ = mediator_class_mock;
    OCMExpect([mediator_class_mock alloc]).andReturn(mediator_);
    __block AccountMenuAccessPoint received_access_point = {};
    OCMExpect([[mediator_class_mock ignoringNonObjectArgs]
                             initWithSyncService:nullptr
                           accountManagerService:nullptr
                                     authService:nullptr
                                 identityManager:nullptr
                                           prefs:nullptr
                  subscriptionEligibilityService:nullptr
                                     accessPoint:access_point
                                             URL:url
                            prepareChangeProfile:[OCMArg any]
                                  avatarProvider:nullptr])
        .andAssignStructParameterToVariable(received_access_point, 6)
        .andCompareObjectAtIndex(url, 7)
        .andReturn(mediator_);
    OCMExpect([mediator_ setDelegate:AssignValueToVariable(delegate_)]);
    OCMExpect([mediator_
        setSyncErrorSettingsCommandHandler:AssignValueToVariable(
                                               sync_error_handler_)]);
    OCMExpect([mediator_ setConsumer:real_view_controller]);

    coordinator_ =
        [[AccountMenuCoordinator alloc] initWithBaseViewController:nil
                                                           browser:browser
                                                        anchorView:nil
                                                       accessPoint:access_point
                                                               URL:url];
    [coordinator_ start];
    EXPECT_EQ(received_access_point, access_point);
  }

  // Stops the coordinator.
  void Stop() {
    OCMExpect([mediator_ disconnect]);
    OCMExpect(mediator_.delegate = nil);
    [coordinator_ stop];
    coordinator_ = nil;
    delegate_ = nil;
    sync_error_handler_ = nil;
    EXPECT_OCMOCK_VERIFY((id)mediator_);
    EXPECT_OCMOCK_VERIFY((id)view_controller_);
    [(id)view_controller_ stopMocking];
    view_controller_ = nil;
    [(id)mediator_ stopMocking];
    mediator_ = nil;
  }

  AccountMenuCoordinator* coordinator_;
  // In practice, `delegate_ == coordinator_`.
  id<AccountMenuMediatorDelegate> delegate_;
  // In practice, `sync_error_handler_ == coordinator_`.
  id<SyncErrorSettingsCommandHandler> sync_error_handler_;
  id<SceneCommands> mock_scene_handler_;
  id<SnackbarCommands> mock_snackbar_commands_handler_;
  id<HelpCommands> mock_help_commands_handler_;
  id<SettingsCommands> mock_settings_commands_handler_;
  FakeSceneState* scene_state_;
  id<BrowserCoordinatorCommands> mock_browser_coordinator_commands_handler_;
  AccountMenuViewController* view_controller_;
  AccountMenuMediator* mediator_;
  id<SyncEncryptionPassphraseTableViewControllerPresentationDelegate>
      presentation_delegate_;
  raw_ptr<FakeSystemIdentityManager> fake_system_identity_manager_;

  syncer::MockSyncService* GetMockSyncService() {
    return static_cast<syncer::MockSyncService*>(
        SyncServiceFactory::GetForProfile(profile_.get()));
  }

 private:
  // Signs in kPrimaryIdentity as primary identity.
  void SigninWithPrimaryIdentity() {
    fake_system_identity_manager_->AddIdentity(kPrimaryIdentity);
    authentication_service()->SignIn(kPrimaryIdentity,
                                     signin_metrics::AccessPoint::kStartPage);
  }

  // Add kSecondaryIdentity as a secondary identity.
  void AddSecondaryIdentity() {
    fake_system_identity_manager_->AddIdentity(kSecondaryIdentity);
  }

  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  TestProfileManagerIOS profile_manager_;
  raw_ptr<ProfileIOS> profile_;
};

#pragma mark - AccountMenuMediatorDelegate

// Tests that `didTapManageYourGoogleAccount` requests the view controller to
// present a view.
TEST_F(AccountMenuCoordinatorTest, testManageYourGoogleAccount) {
  OCMExpect([view_controller_ presentViewController:[OCMArg any]
                                           animated:YES
                                         completion:nil]);
  [delegate_ didTapManageYourGoogleAccount];
  OCMExpect([mediator_ accountMenuIsUsable]);
  AssertOpenAndStop();
}

// Tests that `didTapManageYourGoogleAccount` opens a reauth dialog when the
// primary identity does not have valid auth, and continues the flow after
// successful reauth.
TEST_F(AccountMenuCoordinatorTest, testManageYourGoogleAccountInvalidAuth) {
  FakeSystemIdentityManager::FromSystemIdentityManager(
      GetApplicationContext()->GetSystemIdentityManager())
      ->SetPersistentAuthErrorForAccount(
          CoreAccountId::FromGaiaId(kPrimaryIdentity.gaiaId));

  id reauthMock = OCMClassMock([SigninReauthCoordinator class]);
  OCMExpect([reauthMock alloc]).andReturn(reauthMock);
  //  We can ignore calls to `reauthMock`. If it’s allocated, we can safely
  // assume it’s initialized and started.

  OCMReject([view_controller_ presentViewController:[OCMArg any]
                                           animated:YES
                                         completion:nil]);

  [delegate_ didTapManageYourGoogleAccount];

  EXPECT_OCMOCK_VERIFY(reauthMock);
  AssertOpenAndStop();
}

// Tests that `didTapManageAccounts` has no impact on the view controller and
// mediator.
TEST_F(AccountMenuCoordinatorTest, testEditAccountList) {
  [delegate_ didTapManageAccounts];
  AssertOpenAndStop();
}

// Tests that `signOutFromTargetRect` requests the delegate to be stopped,
// shows a snackbar with an undo action that triggers undo sign-out, and calls
// its completion.
TEST_F(AccountMenuCoordinatorTest, testSignOut) {
  base::RunLoop run_loop;
  base::RepeatingClosure closure = run_loop.QuitClosure();
  CGRect rect = CGRect();
  __block SnackbarMessage* snackbar_message = nil;
  OCMExpect([mock_snackbar_commands_handler_
      showSnackbarMessageOverBrowserToolbar:[OCMArg
                                                checkWithBlock:^BOOL(
                                                    SnackbarMessage* message) {
                                                  snackbar_message = message;
                                                  return YES;
                                                }]]);
  [delegate_ signOutFromTargetRect:rect
                        completion:^(BOOL success, SceneState* scene_state) {
                          EXPECT_TRUE(success);
                          AssertOpenAndStop();
                          closure.Run();
                        }];
  run_loop.Run();
  ASSERT_NE(snackbar_message, nil);
  ASSERT_NE(snackbar_message.action, nil);
  EXPECT_NSEQ(snackbar_message.action.title,
              l10n_util::GetNSString(IDS_IOS_SIGNIN_SNACKBAR_UNDO));
  ASSERT_NE(snackbar_message.action.handler, nil);
  EXPECT_EQ(authentication_service()->GetPrimaryIdentity(), nil);

  OCMExpect([mock_scene_handler_
      showUndoSignoutFromSnackbarForIdentity:kPrimaryIdentity]);
  snackbar_message.action.handler();
}

// Tests that `mediatorWantsToBeDismissed` requests to the delegate to stop the
// coordinator.
TEST_F(AccountMenuCoordinatorTest, testMediatorWantsToBeDismissed) {
  AssertOpenAndStop();
}

// Tests that `triggerSignoutWithTargetRect` calls its
// callback.
TEST_F(AccountMenuCoordinatorTest, testTriggerSignout) {
  OCMExpect([mock_snackbar_commands_handler_
      showSnackbarMessageOverBrowserToolbar:[OCMArg any]]);

  base::RunLoop run_loop;
  base::RepeatingClosure closure = run_loop.QuitClosure();
  CGRect rect = CGRect();
  [delegate_ signOutFromTargetRect:rect
                        completion:^(BOOL success, SceneState* scene_state) {
                          EXPECT_TRUE(success);
                          closure.Run();
                        }];
  run_loop.Run();
  AssertOpenAndStop();
}

#pragma mark - SyncErrorSettingsCommandHandler

// Tests that `openPassphraseDialogWithModalPresentation` has no impact on the
// view controller and mediator. Tests also that the
// `SyncEncryptionPassphraseTableViewController` is allocated, and the view is
// correctly closed when the coordinator is stopped.
TEST_F(AccountMenuCoordinatorTest, testPassphrase) {
  SyncEncryptionPassphraseTableViewController* passphraseViewController =
      [SyncEncryptionPassphraseTableViewController alloc];
  passphraseViewController.presentationDelegate = presentation_delegate_;
  id classMock =
      OCMClassMock([SyncEncryptionPassphraseTableViewController class]);
  OCMExpect([classMock alloc]).andReturn(passphraseViewController);
  [sync_error_handler_ openPassphraseDialogWithModalPresentation:YES];
  AssertOpenAndStop();
  EXPECT_OCMOCK_VERIFY(classMock);
}

// Tests that `openTrustedVaultReauthForFetchKeys` calls
// `showTrustedVaultReauthForFetchKeysFromViewController`.
TEST_F(AccountMenuCoordinatorTest, testFetchKeys) {
  [sync_error_handler_ openTrustedVaultReauthForFetchKeys];
  AssertOpenAndStop();
}

// Tests that `openTrustedVaultReauthForDegradedRecoverability` calls
// `showTrustedVaultReauthForDegradedRecoverabilityFromViewController`.
TEST_F(AccountMenuCoordinatorTest, testDegradedRecoverability) {
  [sync_error_handler_ openTrustedVaultReauthForDegradedRecoverability];
  AssertOpenAndStop();
}

// Tests that `openMDMErrorDialogWithSystemIdentity:` notifies the mediator once
// the MDM dialog flow finishes.
TEST_F(AccountMenuCoordinatorTest, testMDMError) {
  OCMExpect([mediator_ accountMenuIsUsable]);
  [sync_error_handler_ openMDMErrorDialogWithSystemIdentity:kPrimaryIdentity];
  AssertOpenAndStop();
}

// Tests that `openBookmarksLimitExceededHelp` opens the help center article.
TEST_F(AccountMenuCoordinatorTest, testBookmarksLimitExceededHelp) {
  EXPECT_CALL(*GetMockSyncService(),
              AcknowledgeBookmarksLimitExceededError(
                  syncer::SyncService::BookmarksLimitExceededHelpClickedSource::
                      kAccountMenu));

  OCMExpect([mock_scene_handler_ closePresentedViewsAndOpenURL:[OCMArg any]]);
  [sync_error_handler_ openBookmarksLimitExceededHelp];
  AssertOpenAndStop();
}

// Tests that stopping the coordinator clears the mediator delegate before
// disconnecting the mediator.
TEST_F(AccountMenuCoordinatorTest,
       testStopClearsMediatorDelegateBeforeDisconnect) {
  OCMExpect(view_controller_.dataSource = nil);
  OCMExpect(mediator_.consumer = nil);
  OCMExpect(view_controller_.mutator = nil);
  __block BOOL delegate_cleared = NO;
  OCMExpect([mediator_ setDelegate:nil]).andDo(^(NSInvocation*) {
    delegate_cleared = YES;
  });
  OCMExpect([mediator_ disconnect]).andDo(^(NSInvocation*) {
    EXPECT_TRUE(delegate_cleared);
  });

  [coordinator_ stop];
  coordinator_ = nil;
  delegate_ = nil;
  sync_error_handler_ = nil;
}
