// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/signin/model/account_consistency_browser_agent.h"

#import "base/memory/raw_ptr.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/gtest_util.h"
#import "components/signin/public/base/signin_pref_names.h"
#import "components/test/ios/test_utils.h"
#import "ios/chrome/browser/lens/model/lens_browser_agent.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_activation_level.h"
#import "ios/chrome/browser/shared/coordinator/scene/test/fake_scene_state.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/browser/browser_provider_interface.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_manager_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_opener.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/open_new_tab_command.h"
#import "ios/chrome/browser/shared/public/commands/primary_account_reauth_commands.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/commands/scene_sign_in_commands.h"
#import "ios/chrome/browser/shared/public/commands/settings_commands.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/signin/model/fake_system_identity.h"
#import "ios/chrome/browser/signin/model/fake_system_identity_manager.h"
#import "ios/chrome/browser/signin/model/signin_test_util.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/sync/model/test_sync_service_utils.h"
#import "ios/chrome/browser/web/model/web_navigation_browser_agent.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/test/fakes/fake_navigation_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

class AccountConsistencyBrowserAgentTest : public PlatformTest {
 public:
  explicit AccountConsistencyBrowserAgentTest() = default;

  void SetUp() override {
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        AuthenticationServiceFactory::GetInstance(),
        AuthenticationServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindOnce(&CreateTestSyncService));
    personal_profile_ =
        profile_manager_.AddProfileWithBuilder(std::move(builder));
    scene_state_ =
        [[FakeSceneState alloc] initWithProfile:personal_profile_.get()];
    scene_state_.activationLevel = SceneActivationLevelForegroundActive;
    browser_ = scene_state_.browserProviderInterface.mainBrowser;

    mock_scene_handler_ = OCMStrictProtocolMock(@protocol(SceneCommands));
    [browser_->GetCommandDispatcher()
        startDispatchingToTarget:mock_scene_handler_
                     forProtocol:@protocol(SceneCommands)];
    mock_scene_sign_in_handler_ =
        OCMStrictProtocolMock(@protocol(SceneSignInCommands));
    [browser_->GetCommandDispatcher()
        startDispatchingToTarget:mock_scene_sign_in_handler_
                     forProtocol:@protocol(SceneSignInCommands)];
    settings_commands_mock_ =
        OCMStrictProtocolMock(@protocol(SettingsCommands));
    [browser_->GetCommandDispatcher()
        startDispatchingToTarget:settings_commands_mock_
                     forProtocol:@protocol(SettingsCommands)];
    primary_account_reauth_commands_mock_ =
        OCMStrictProtocolMock(@protocol(PrimaryAccountReauthCommands));
    [browser_->GetCommandDispatcher()
        startDispatchingToTarget:primary_account_reauth_commands_mock_
                     forProtocol:@protocol(PrimaryAccountReauthCommands)];

    base_view_controller_mock_ = OCMStrictClassMock([UIViewController class]);
    LensBrowserAgent::CreateForBrowser(browser_);
    WebNavigationBrowserAgent::CreateForBrowser(browser_);
    AccountConsistencyBrowserAgent::CreateForBrowser(
        browser_, base_view_controller_mock_,
        AuthenticationServiceFactory::GetForProfile(personal_profile_.get()));
    agent_ = AccountConsistencyBrowserAgent::FromBrowser(browser_);

    WebStateList* web_state_list = browser_->GetWebStateList();
    auto test_web_state = std::make_unique<web::FakeWebState>();
    test_web_state->SetNavigationManager(
        std::make_unique<web::FakeNavigationManager>());
    web_state_list->InsertWebState(std::move(test_web_state),
                                   WebStateList::InsertionParams::AtIndex(0));
    web_state_list->ActivateWebStateAt(0);
  }

  void TearDown() override {
    EXPECT_OCMOCK_VERIFY((id)mock_scene_handler_);
    EXPECT_OCMOCK_VERIFY((id)mock_scene_sign_in_handler_);
    EXPECT_OCMOCK_VERIFY((id)settings_commands_mock_);
    EXPECT_OCMOCK_VERIFY((id)primary_account_reauth_commands_mock_);
    EXPECT_OCMOCK_VERIFY((id)base_view_controller_mock_);
    agent_ = nullptr;
    browser_ = nullptr;
    [scene_state_ shutdown];
    scene_state_ = nil;
  }

 protected:
  // Returns the `FakeSystemIdentityManager` from the application context.
  FakeSystemIdentityManager* GetSystemIdentityManager() {
    return FakeSystemIdentityManager::FromSystemIdentityManager(
        GetApplicationContext()->GetSystemIdentityManager());
  }

  // Signs the user in an account with a fake identity.
  void SignIn() {
    FakeSystemIdentity* fake_identity = [FakeSystemIdentity fakeIdentity1];
    GetSystemIdentityManager()->AddIdentity(fake_identity);
    AuthenticationService* auth_service =
        AuthenticationServiceFactory::GetForProfile(personal_profile_.get());
    auth_service->SignIn(fake_identity,
                         signin_metrics::AccessPoint::kStartPage);
  }

  const GURL url_ = GURL("https://www.example.com");
  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  TestProfileManagerIOS profile_manager_;
  raw_ptr<TestProfileIOS> personal_profile_ = nullptr;
  FakeSceneState* scene_state_ = nil;
  raw_ptr<Browser> browser_ = nullptr;
  raw_ptr<AccountConsistencyBrowserAgent> agent_ = nullptr;
  id<SceneCommands> mock_scene_handler_;
  id<SceneSignInCommands> mock_scene_sign_in_handler_;
  id<SettingsCommands> settings_commands_mock_;
  id<PrimaryAccountReauthCommands> primary_account_reauth_commands_mock_;
  UIViewController* base_view_controller_mock_;
};

// Tests the command sent by OnGoIncognito() when there is no URL.
TEST_F(AccountConsistencyBrowserAgentTest, OnGoIncognitoWithNoURL) {
  __block OpenNewTabCommand* received_command = nil;
  OCMExpect([mock_scene_handler_
      openURLInNewTab:AssignValueToVariable(received_command)]);
  agent_->OnGoIncognito(GURL(),
                        browser_->GetWebStateList()->GetActiveWebState());
  EXPECT_NE(received_command, nil);
  EXPECT_TRUE(received_command.inIncognito);
  EXPECT_FALSE(received_command.inBackground);
  EXPECT_EQ(received_command.URL, GURL());
}

// Tests the command sent by OnGoIncognito() when there is a valid URL.
TEST_F(AccountConsistencyBrowserAgentTest, OnGoIncognitoWithURL) {
  // This URL is not opened.
  __block OpenNewTabCommand* received_command = nil;
  OCMExpect([mock_scene_handler_
      openURLInNewTab:AssignValueToVariable(received_command)]);
  agent_->OnGoIncognito(url_, browser_->GetWebStateList()->GetActiveWebState());
  EXPECT_NE(received_command, nil);
  EXPECT_TRUE(received_command.inIncognito);
  EXPECT_FALSE(received_command.inBackground);
  EXPECT_EQ(received_command.URL, url_);
}

// Tests OnAddAccount() to not send ShowSigninCommand if a view controller is
// presented on top of the base view controller.
// See http://crbug.com/1399464.
TEST_F(AccountConsistencyBrowserAgentTest, OnAddAccountWithPresentedView) {
  OCMStub([base_view_controller_mock_ presentedViewController])
      .andReturn([[UIViewController alloc] init]);
  agent_->OnAddAccount(GURL(), "",
                       browser_->GetWebStateList()->GetActiveWebState());
  // Expect [mock_scene_sign_in_handler_ showSignin:baseViewController:] to not
  // be called. This is ensured by TearDown because mock_scene_sign_in_handler_
  // is a strict mock.
}

// Tests OnAddAccount() to show present a view controller if there is no view
// presented on top of the base view controller. See http://crbug.com/1399464.
TEST_F(AccountConsistencyBrowserAgentTest, OnAddAccountWithoutPresentedView) {
  OCMStub([base_view_controller_mock_ presentedViewController])
      .andReturn((id)nil);
  signin_metrics::AccessPoint access_point =
      signin_metrics::AccessPoint::kAccountConsistencyService;
  OCMExpect([primary_account_reauth_commands_mock_
      showAddAccountWithAccessPoint:access_point
                     prefilledEmail:@"test"]);
  agent_->OnAddAccount(GURL(), "test",
                       browser_->GetWebStateList()->GetActiveWebState());
}

TEST_F(AccountConsistencyBrowserAgentTest, OnAddAccountShowsAccountMenu) {
  SignIn();
  FakeSystemIdentity* fake_identity2 = [FakeSystemIdentity fakeIdentity2];
  GetSystemIdentityManager()->AddIdentity(fake_identity2);
  AddManagedProfileWithBuilder(profile_manager_,
                               [FakeSystemIdentity fakeManagedIdentity]);

  OCMStub([base_view_controller_mock_ presentedViewController])
      .andReturn((id)nil);

  // Since there is another profile, the agent should trigger the account menu
  // instead of the add-account flow.
  OCMExpect([mock_scene_handler_ showAccountMenuFromWebWithURL:url_]);
  // The expected email is foo2@gmail.com. Using foo.2 instead allows to check
  // adding account with a non-canonical email.
  agent_->OnAddAccount(url_, "foo.2@gmail.com",
                       browser_->GetWebStateList()->GetActiveWebState());
}

// Tests that calling the `OnRestoreGaiaCookies()` callback invokes the account
// notification command.
TEST_F(AccountConsistencyBrowserAgentTest, OnRestorGaiaCookiesCallsCommand) {
  OCMExpect(
      [mock_scene_handler_ showSigninAccountNotificationFromViewController:
                               base_view_controller_mock_]);
  agent_->OnRestoreGaiaCookies();
  // Expect -showSigninAccountNotificationFromViewController to have
  // been called. This is ensured by TearDown because mock_scene_handler_
  // is a strict mock.
}

// Tests that OnAddAccount with a email not of a secondary account opens the add
// account view.
TEST_F(AccountConsistencyBrowserAgentTest, OnAddAccountShowsAddAccount) {
  SignIn();
  AddManagedProfileWithBuilder(profile_manager_,
                               [FakeSystemIdentity fakeManagedIdentity]);

  OCMStub([base_view_controller_mock_ presentedViewController])
      .andReturn((id)nil);
  NSString* email = @"foo3@gmail.com";

  // Since there is another profile, the agent should trigger the account menu
  // instead of the add-account flow.
  signin_metrics::AccessPoint access_point =
      signin_metrics::AccessPoint::kAccountConsistencyService;
  OCMExpect([primary_account_reauth_commands_mock_
      showAddAccountWithAccessPoint:access_point
                     prefilledEmail:email]);
  agent_->OnAddAccount(url_, base::SysNSStringToUTF8(email),
                       browser_->GetWebStateList()->GetActiveWebState());
}

// Tests that `OnAddAccount()` with an email of an account on device when the
// user is signed out shows the web sign-in promo bottom sheet with prefilled
// email.
TEST_F(AccountConsistencyBrowserAgentTest,
       OnAddAccountShowsWebSigninPromoWithPrefilledEmail) {
  FakeSystemIdentity* fake_identity = [FakeSystemIdentity fakeIdentity2];
  GetSystemIdentityManager()->AddIdentity(fake_identity);

  OCMStub([base_view_controller_mock_ presentedViewController])
      .andReturn((id)nil);

  OCMExpect([mock_scene_sign_in_handler_
      showWebSigninPromoFromViewController:base_view_controller_mock_
                                       URL:url_
                            prefilledEmail:fake_identity.userEmail]);

  agent_->OnAddAccount(url_, base::SysNSStringToUTF8(fake_identity.userEmail),
                       browser_->GetWebStateList()->GetActiveWebState());
}

// Tests that calling the `OnManageAccounts()` callback invokes the account
// settings command.
TEST_F(AccountConsistencyBrowserAgentTest, OnManageAccountsCallsCommand) {
  OCMExpect([settings_commands_mock_
      showAccountsSettingsFromViewController:base_view_controller_mock_
                        skipIfUINotAvailable:YES]);
  agent_->OnManageAccounts(GURL(),
                           browser_->GetWebStateList()->GetActiveWebState());
  // Expect -showAccountsSettingsFromViewController:skipIfUINotAvailable: to
  // have been called. This is ensured by TearDown because
  // settings_commands_mock_ is a strict mock.
}

// Tests that OnAddAccount with a email of a secondary account opens the account
// menu.
TEST_F(AccountConsistencyBrowserAgentTest, OnManageAccountsShowsAccountMenu) {
  SignIn();
  AddManagedProfileWithBuilder(profile_manager_,
                               [FakeSystemIdentity fakeManagedIdentity]);

  // Since there is another profile, the agent should trigger the account menu
  // instead of the manage accounts screen.
  OCMExpect([mock_scene_handler_ showAccountMenuFromWebWithURL:url_]);
  agent_->OnManageAccounts(url_,
                           browser_->GetWebStateList()->GetActiveWebState());
  // Expect showAccountsSettingsFromViewController:skipIfUINotAvailable: to not
  // be called. This is ensured by TearDown because mock_scene_handler_
  // is a strict mock.
}

// Tests that calling the `OnShowConsistencyPromo()` callback with the active
// web state invokes the command to show the signing promo.
TEST_F(AccountConsistencyBrowserAgentTest,
       OnShowConsistencyPromoWithCurrentWebState) {
  // Activate a web state and pass that web state into `OnShowConsistencyPromo`.
  WebStateList* web_state_list = browser_.get()->GetWebStateList();
  web_state_list->ActivateWebStateAt(0);
  web::WebState* web_state =
      browser_.get()->GetWebStateList()->GetActiveWebState();
  OCMExpect([mock_scene_sign_in_handler_
      showWebSigninPromoFromViewController:base_view_controller_mock_
                                       URL:url_
                            prefilledEmail:nil]);
  agent_->OnShowConsistencyPromo(url_, web_state);
  // Expect -showWebSigninPromoFromViewController:URL: to have been called.
  // This is ensured by TearDown because mock_scene_sign_in_handler_ is a strict
  // mock.
}

// Tests that calling the `OnShowConsistencyPromo()` callback with a non-active
// web state does not invoke the command to show the signing promo.
TEST_F(AccountConsistencyBrowserAgentTest,
       OnShowConsistencyPromoWithOtherWebState) {
  // Activate the first web state.
  WebStateList* web_state_list = browser_.get()->GetWebStateList();
  web_state_list->ActivateWebStateAt(0);
  // Insert another web state, but don't activate it. Pass this web state in to
  // `OnShowConsistencyPromo`.
  auto test_web_state = std::make_unique<web::FakeWebState>();
  WebStateOpener opener;
  web_state_list->InsertWebState(
      std::move(test_web_state),
      WebStateList::InsertionParams::AtIndex(1).WithOpener(opener));
  web::WebState* web_state = web_state_list->GetWebStateAt(1);
  agent_->OnShowConsistencyPromo(url_, web_state);
  // Expect -showWebSigninPromoFromViewController:URL: to have not been called.
  // This is ensured by TearDown because mock_scene_sign_in_handler_ is a strict
  // mock.
}

// Tests that calling the `OnManageAccounts()` callback with a non-active
// web state does not invoke any command.
TEST_F(AccountConsistencyBrowserAgentTest, OnManageAccountsWithOtherWebState) {
  WebStateList* web_state_list = browser_.get()->GetWebStateList();
  web_state_list->ActivateWebStateAt(0);
  auto test_web_state = std::make_unique<web::FakeWebState>();
  WebStateOpener opener;
  web_state_list->InsertWebState(
      std::move(test_web_state),
      WebStateList::InsertionParams::AtIndex(1).WithOpener(opener));
  web::WebState* web_state = web_state_list->GetWebStateAt(1);
  agent_->OnManageAccounts(url_, web_state);
}

// Tests that calling the `OnAddAccount()` callback with a non-active
// web state does not invoke any command.
TEST_F(AccountConsistencyBrowserAgentTest, OnAddAccountWithOtherWebState) {
  WebStateList* web_state_list = browser_.get()->GetWebStateList();
  web_state_list->ActivateWebStateAt(0);
  auto test_web_state = std::make_unique<web::FakeWebState>();
  WebStateOpener opener;
  web_state_list->InsertWebState(
      std::move(test_web_state),
      WebStateList::InsertionParams::AtIndex(1).WithOpener(opener));
  web::WebState* web_state = web_state_list->GetWebStateAt(1);
  agent_->OnAddAccount(url_, "test", web_state);
}

// Tests that calling the `OnGoIncognito()` callback with a non-active
// web state does not invoke any command.
TEST_F(AccountConsistencyBrowserAgentTest, OnGoIncognitoWithOtherWebState) {
  WebStateList* web_state_list = browser_->GetWebStateList();
  web_state_list->ActivateWebStateAt(0);
  auto test_web_state = std::make_unique<web::FakeWebState>();
  WebStateOpener opener;
  web_state_list->InsertWebState(
      std::move(test_web_state),
      WebStateList::InsertionParams::AtIndex(1).WithOpener(opener));
  web::WebState* web_state = web_state_list->GetWebStateAt(1);
  agent_->OnGoIncognito(url_, web_state);
}

// Tests that calling `OnShowConsistencyPromo()` on a regular browser when
// incognito is the current active browser does not invoke any command.
TEST_F(AccountConsistencyBrowserAgentTest,
       OnShowConsistencyPromoWhenIncognitoIsActive) {
  [scene_state_
      setCurrentBrowser:scene_state_.browserProviderInterface.incognitoBrowser];
  agent_->OnShowConsistencyPromo(
      url_, browser_->GetWebStateList()->GetActiveWebState());
}

// Tests that calling `OnManageAccounts()` on a regular browser when incognito
// is the current active browser does not invoke any command.
TEST_F(AccountConsistencyBrowserAgentTest,
       OnManageAccountsWhenIncognitoIsActive) {
  [scene_state_
      setCurrentBrowser:scene_state_.browserProviderInterface.incognitoBrowser];
  agent_->OnManageAccounts(url_,
                           browser_->GetWebStateList()->GetActiveWebState());
  // As the scene is changed, this OnAddAccount is dropped, and the mocks are
  // not asked to present anything, as opposed to OnManageAccountsCallsCommand.
}

// Tests that calling `OnAddAccount()` on a regular browser when incognito
// is the current active browser does not invoke any command.
TEST_F(AccountConsistencyBrowserAgentTest, OnAddAccountWhenIncognitoIsActive) {
  [scene_state_
      setCurrentBrowser:scene_state_.browserProviderInterface.incognitoBrowser];
  agent_->OnAddAccount(url_, "test",
                       browser_->GetWebStateList()->GetActiveWebState());
  // As the scene is changed, this OnAddAccount is dropped, and the mocks are
  // not asked to present anything, as opposed to OnAddAccountWithPresentedView.
}

// Tests that calling `OnGoIncognito()` on a regular browser when incognito
// is the current active browser does not invoke any command.
TEST_F(AccountConsistencyBrowserAgentTest, OnGoIncognitoWhenIncognitoIsActive) {
  [scene_state_
      setCurrentBrowser:scene_state_.browserProviderInterface.incognitoBrowser];
  agent_->OnGoIncognito(url_, browser_->GetWebStateList()->GetActiveWebState());
  // As the scene is changed, this OnAddAccount is dropped, and the mocks are
  // not asked to present anything, as opposed to OnGoIncognitoWithURL.
}

// Tests that `SigninEnabled()` returns true when sign-in is allowed, and false
// when sign-in is disabled.
TEST_F(AccountConsistencyBrowserAgentTest, SigninEnabled) {
  EXPECT_TRUE(agent_->SigninEnabled());
  GetApplicationContext()->GetLocalState()->SetBoolean(
      prefs::kSigninAllowedOnDevice, false);
  EXPECT_FALSE(agent_->SigninEnabled());
}

// Tests that calling `OnManageAccounts()` when sign-in is disabled triggers a
// CHECK crash.
TEST_F(AccountConsistencyBrowserAgentTest,
       OnManageAccountsSigninDisabledCrash) {
  GetApplicationContext()->GetLocalState()->SetBoolean(
      prefs::kSigninAllowedOnDevice, false);
  EXPECT_CHECK_DEATH(agent_->OnManageAccounts(
      GURL(), browser_->GetWebStateList()->GetActiveWebState()));
}

// Tests that calling `OnAddAccount()` when sign-in is disabled triggers a
// CHECK crash.
TEST_F(AccountConsistencyBrowserAgentTest, OnAddAccountSigninDisabledCrash) {
  GetApplicationContext()->GetLocalState()->SetBoolean(
      prefs::kSigninAllowedOnDevice, false);
  EXPECT_CHECK_DEATH(agent_->OnAddAccount(
      GURL(), "", browser_->GetWebStateList()->GetActiveWebState()));
}
