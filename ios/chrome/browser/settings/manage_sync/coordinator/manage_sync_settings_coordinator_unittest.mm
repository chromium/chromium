// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/settings/manage_sync/coordinator/manage_sync_settings_coordinator.h"

#import <UIKit/UIKit.h>

#import "base/memory/raw_ptr.h"
#import "base/test/task_environment.h"
#import "components/prefs/pref_service.h"
#import "components/signin/public/base/consent_level.h"
#import "components/signin/public/base/signin_metrics.h"
#import "components/signin/public/identity_manager/account_info.h"
#import "components/signin/public/identity_manager/identity_manager.h"
#import "components/subscription_eligibility/subscription_eligibility_service.h"
#import "components/sync/service/sync_service.h"
#import "components/sync/test/mock_sync_service.h"
#import "components/test/ios/test_utils.h"
#import "google_apis/gaia/core_account_id.h"
#import "ios/chrome/browser/authentication/signin/reauth/coordinator/signin_reauth_coordinator.h"
#import "ios/chrome/browser/settings/manage_sync/coordinator/manage_sync_settings_command_handler.h"
#import "ios/chrome/browser/settings/manage_sync/coordinator/manage_sync_settings_mediator.h"
#import "ios/chrome/browser/settings/manage_sync/public/sync_error_settings_command_handler.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_manager_ios.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/commands/settings_commands.h"
#import "ios/chrome/browser/shared/public/commands/snackbar_commands.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/signin/model/chrome_account_manager_service.h"
#import "ios/chrome/browser/signin/model/fake_system_identity.h"
#import "ios/chrome/browser/signin/model/fake_system_identity_manager.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/signin/model/system_identity.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/url_loading/model/fake_url_loading_browser_agent.h"
#import "ios/chrome/browser/url_loading/model/url_loading_browser_agent.h"
#import "ios/chrome/browser/url_loading/model/url_loading_notifier_browser_agent.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

class ManageSyncSettingsCoordinatorTest : public PlatformTest {
 protected:
  // PlatformTest:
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

    FakeSystemIdentityManager* fake_system_identity_manager =
        FakeSystemIdentityManager::FromSystemIdentityManager(
            GetApplicationContext()->GetSystemIdentityManager());
    fake_system_identity_manager->AddIdentity(
        [FakeSystemIdentity fakeIdentity1]);
    AuthenticationServiceFactory::GetForProfile(profile_.get())
        ->SignIn([FakeSystemIdentity fakeIdentity1],
                 signin_metrics::AccessPoint::kStartPage);

    browser_ = std::make_unique<TestBrowser>(profile_.get());

    UrlLoadingNotifierBrowserAgent::CreateForBrowser(browser_.get());
    FakeUrlLoadingBrowserAgent::InjectForBrowser(browser_.get());

    mock_sync_service_ = static_cast<syncer::MockSyncService*>(
        SyncServiceFactory::GetForProfile(profile_.get()));

    CommandDispatcher* dispatcher = browser_->GetCommandDispatcher();
    scene_handler_mock_ = OCMStrictProtocolMock(@protocol(SceneCommands));
    [dispatcher startDispatchingToTarget:scene_handler_mock_
                             forProtocol:@protocol(SceneCommands)];
    settings_handler_mock_ = OCMStrictProtocolMock(@protocol(SettingsCommands));
    [dispatcher startDispatchingToTarget:settings_handler_mock_
                             forProtocol:@protocol(SettingsCommands)];
    snackbar_handler_mock_ = OCMStrictProtocolMock(@protocol(SnackbarCommands));
    [dispatcher startDispatchingToTarget:snackbar_handler_mock_
                             forProtocol:@protocol(SnackbarCommands)];

    mediator_mock_ = OCMStrictClassMock([ManageSyncSettingsMediator class]);
    OCMExpect([(id)mediator_mock_ alloc]).andReturn(mediator_mock_);
    OCMExpect(
        [mediator_mock_ initWithSyncService:ios::OCM::AnyPointer<
                                                syncer::SyncService>()
                            identityManager:ios::OCM::AnyPointer<
                                                signin::IdentityManager>()
                      authenticationService:ios::OCM::AnyPointer<
                                                AuthenticationService>()
                      accountManagerService:ios::OCM::AnyPointer<
                                                ChromeAccountManagerService>()
                                prefService:ios::OCM::AnyPointer<PrefService>()
             subscriptionEligibilityService:
                 ios::OCM::AnyPointer<subscription_eligibility::
                                          SubscriptionEligibilityService>()])
        .andReturn(mediator_mock_);
    OCMExpect(
        [mediator_mock_ setCommandHandler:AssignValueToVariable(
                                              manage_sync_settings_handler_)]);
    OCMExpect([mediator_mock_
        setSyncErrorHandler:AssignValueToVariable(sync_error_handler_)]);
    OCMExpect([mediator_mock_ setForcedSigninEnabled:NO]);
    OCMExpect([mediator_mock_ setIsEEAAccount:NO]).ignoringNonObjectArgs();
    OCMExpect([mediator_mock_ overrideViewControllerTitle]).andReturn(nil);
    OCMExpect([mediator_mock_ setConsumer:[OCMArg any]]);

    base_navigation_controller_ = [[UINavigationController alloc] init];
    coordinator_ = [[ManageSyncSettingsCoordinator alloc]
        initWithBaseNavigationController:base_navigation_controller_
                                 browser:browser_.get()];
    [coordinator_ start];
    ASSERT_TRUE(manage_sync_settings_handler_);
    ASSERT_TRUE(sync_error_handler_);
  }

  void TearDown() override {
    if (coordinator_) {
      OCMExpect([mediator_mock_ disconnect]);
      [coordinator_ stop];
      coordinator_ = nil;
    }
    manage_sync_settings_handler_ = nil;
    sync_error_handler_ = nil;
    EXPECT_OCMOCK_VERIFY((OCMockObject*)scene_handler_mock_);
    EXPECT_OCMOCK_VERIFY((OCMockObject*)settings_handler_mock_);
    EXPECT_OCMOCK_VERIFY((OCMockObject*)snackbar_handler_mock_);
    EXPECT_OCMOCK_VERIFY((id)mediator_mock_);
    [(id)mediator_mock_ stopMocking];
    mediator_mock_ = nil;
    PlatformTest::TearDown();
  }

  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  TestProfileManagerIOS profile_manager_;
  raw_ptr<ProfileIOS> profile_;
  std::unique_ptr<TestBrowser> browser_;
  raw_ptr<syncer::MockSyncService> mock_sync_service_;
  id<SceneCommands> scene_handler_mock_;
  id<SettingsCommands> settings_handler_mock_;
  id<SnackbarCommands> snackbar_handler_mock_;
  ManageSyncSettingsMediator* mediator_mock_;
  UINavigationController* base_navigation_controller_;
  ManageSyncSettingsCoordinator* coordinator_;
  id<ManageSyncSettingsCommandHandler> manage_sync_settings_handler_;
  id<SyncErrorSettingsCommandHandler> sync_error_handler_;
};

// Tests that openBookmarksLimitExceededHelp acknowledges the error and opens
// the help center article.
TEST_F(ManageSyncSettingsCoordinatorTest, TestOpenBookmarksLimitExceededHelp) {
  EXPECT_CALL(*mock_sync_service_,
              AcknowledgeBookmarksLimitExceededError(
                  syncer::SyncService::BookmarksLimitExceededHelpClickedSource::
                      kSettings));

  OCMExpect([scene_handler_mock_ closePresentedViewsAndOpenURL:[OCMArg any]]);

  [sync_error_handler_ openBookmarksLimitExceededHelp];
}

// Tests that showManageYourGoogleAccount opens a reauth dialog when the
// primary identity does not have valid auth.
TEST_F(ManageSyncSettingsCoordinatorTest,
       TestShowManageYourGoogleAccountInvalidAuth) {
  FakeSystemIdentityManager::FromSystemIdentityManager(
      GetApplicationContext()->GetSystemIdentityManager())
      ->SetPersistentAuthErrorForAccount(
          CoreAccountId::FromGaiaId([FakeSystemIdentity fakeIdentity1].gaiaId));

  CoreAccountInfo expected_account =
      IdentityManagerFactory::GetForProfile(profile_.get())
          ->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin);
  SigninReauthCoordinator* reauth_mock =
      OCMStrictClassMock([SigninReauthCoordinator class]);
  OCMExpect([(id)reauth_mock alloc]).andReturn(reauth_mock);
  OCMExpect([reauth_mock
                initWithBaseViewController:[OCMArg any]
                                   browser:browser_.get()
                                   account:expected_account
                         reauthAccessPoint:signin_metrics::ReauthAccessPoint::
                                               kAccountSettings])
      .ignoringNonObjectArgs()
      .andCompareObjectAtIndex(expected_account, 2)
      .andReturn(reauth_mock);
  OCMExpect(
      [reauth_mock setDelegate:static_cast<id<SigninReauthCoordinatorDelegate>>(
                                   coordinator_)]);
  OCMExpect([reauth_mock start]);

  [manage_sync_settings_handler_ showManageYourGoogleAccount];

  OCMExpect([mediator_mock_ disconnect]);
  OCMExpect([reauth_mock setDelegate:nil]);
  OCMExpect([reauth_mock stop]);
  [coordinator_ stop];
  coordinator_ = nil;

  EXPECT_OCMOCK_VERIFY((id)reauth_mock);
  [(id)reauth_mock stopMocking];
}
