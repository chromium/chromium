// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/policy/model/policy_watcher_browser_agent.h"

#import <string_view>
#import <utility>
#import <vector>

#import "base/apple/backup_util.h"
#import "base/apple/foundation_util.h"
#import "base/files/file_path.h"
#import "base/files/file_util.h"
#import "base/files/scoped_temp_dir.h"
#import "base/memory/raw_ptr.h"
#import "base/path_service.h"
#import "base/run_loop.h"
#import "base/scoped_observation.h"
#import "base/task/thread_pool/thread_pool_instance.h"
#import "base/test/ios/wait_util.h"
#import "base/values.h"
#import "build/build_config.h"
#import "components/policy/core/common/policy_pref_names.h"
#import "components/pref_registry/pref_registry_syncable.h"
#import "components/prefs/pref_service.h"
#import "components/signin/public/base/consent_level.h"
#import "components/signin/public/base/signin_pref_names.h"
#import "components/sync/base/pref_names.h"
#import "components/sync/test/test_sync_service.h"
#import "components/sync_preferences/pref_service_mock_factory.h"
#import "components/sync_preferences/pref_service_syncable.h"
#import "ios/chrome/app/application_delegate/app_state.h"
#import "ios/chrome/app/profile/profile_state.h"
#import "ios/chrome/browser/policy/model/policy_util.h"
#import "ios/chrome/browser/policy/model/policy_watcher_browser_agent_observer_bridge.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/test/fake_scene_state.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/browser/browser_provider_interface.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_manager_ios.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/policy_change_commands.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/signin/model/authentication_service_observer.h"
#import "ios/chrome/browser/signin/model/fake_system_identity.h"
#import "ios/chrome/browser/signin/model/fake_system_identity_manager.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/sync/model/test_sync_service_utils.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

using sync_preferences::PrefServiceMockFactory;
using sync_preferences::PrefServiceSyncable;
using user_prefs::PrefRegistrySyncable;
using web::WebTaskEnvironment;

namespace {

// Waits for `AuthenticationServiceObserver::OnPrimaryAccountRestricted()`.
class PrimaryAccountRestrictedWaiter : public AuthenticationServiceObserver {
 public:
  explicit PrimaryAccountRestrictedWaiter(AuthenticationService* auth_service) {
    observation_.Observe(auth_service);
  }

  void Wait() { run_loop_.Run(); }

  // AuthenticationServiceObserver implementation.
  void OnPrimaryAccountRestricted() override { run_loop_.Quit(); }

 private:
  base::RunLoop run_loop_;
  base::ScopedObservation<AuthenticationService, AuthenticationServiceObserver>
      observation_{this};
};

}  // namespace

class PolicyWatcherBrowserAgentTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        AuthenticationServiceFactory::GetInstance(),
        AuthenticationServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindOnce(&CreateTestSyncService));
    profile_ = profile_manager_.AddProfileWithBuilder(std::move(builder));

    // Set the initial pref value.
    GetLocalState()->SetInteger(prefs::kBrowserSigninPolicy,
                                static_cast<int>(BrowserSigninMode::kEnabled));

    // SceneState.
    app_state_ = [[AppState alloc] initWithStartupInformation:nil];
    profile_state_ = [[ProfileState alloc] initWithAppState:app_state_];
    scene_state_ = [[FakeSceneState alloc] initWithProfile:profile_.get()];
    scene_state_.profileState = profile_state_;
    scene_state_.activationLevel = SceneActivationLevelForegroundActive;
    scene_state_.UIEnabled = YES;

    // Create the Browser Agent under test.
    PolicyWatcherBrowserAgent::CreateForBrowser(browser());
  }

  void TearDown() override {
    PolicyWatcherBrowserAgent::SetAppGroupPathsForTesting(nullptr);
    @autoreleasepool {
      [scene_state_ shutdown];
      scene_state_ = nil;
    }
  }

  // Signs in with `fakeIdentity1` in the authentication service.
  void SignIn() { SignIn([FakeSystemIdentity fakeIdentity1]); }

  // Signs in with `identity` in the authentication service.
  void SignIn(FakeSystemIdentity* identity) {
    FakeSystemIdentityManager* system_identity_manager =
        FakeSystemIdentityManager::FromSystemIdentityManager(
            GetApplicationContext()->GetSystemIdentityManager());
    system_identity_manager->AddIdentity(identity);
    AuthenticationServiceFactory::GetForProfile(profile_.get())
        ->SignIn(identity, signin_metrics::AccessPoint::kStartPage);
  }

  // Restricts device accounts to `pattern` and waits until
  // `AuthenticationService` signs out the restricted primary account and
  // notifies its observers.
  void RestrictAccountsToPatternAndWait(std::string_view pattern) {
    PrimaryAccountRestrictedWaiter waiter(
        AuthenticationServiceFactory::GetForProfile(profile_.get()));
    base::ListValue allowed_patterns;
    allowed_patterns.Append(pattern);
    GetLocalState()->SetList(prefs::kRestrictAccountsToPatterns,
                             std::move(allowed_patterns));
    waiter.Wait();
  }

  PrefService* GetLocalState() {
    return GetApplicationContext()->GetLocalState();
  }

  Browser* browser() {
    return scene_state_.browserProviderInterface.mainBrowser;
  }

  PolicyWatcherBrowserAgent* agent() {
    return PolicyWatcherBrowserAgent::FromBrowser(browser());
  }

  signin::IdentityManager* identity_manager() {
    return IdentityManagerFactory::GetForProfile(profile_.get());
  }

  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  TestProfileManagerIOS profile_manager_;
  raw_ptr<TestProfileIOS> profile_;
  raw_ptr<PolicyWatcherBrowserAgent> agent_;
  FakeSceneState* scene_state_;

  // Keep app_state_ alive as it is a weak property of the scene state.
  AppState* app_state_;
  ProfileState* profile_state_;
};

#pragma mark - Tests.

// Tests that the browser agent doesn't monitor the pref if Initialize hasn't
// been called.
TEST_F(PolicyWatcherBrowserAgentTest, NoObservationIfNoInitialize) {
  // Set the initial pref value.
  GetLocalState()->SetInteger(prefs::kBrowserSigninPolicy,
                              static_cast<int>(BrowserSigninMode::kEnabled));

  // Set up the mock observer handler as strict mock. Calling it will fail the
  // test.
  id mockObserver =
      OCMStrictProtocolMock(@protocol(PolicyWatcherBrowserAgentObserving));
  PolicyWatcherBrowserAgentObserverBridge bridge(mockObserver);
  agent()->AddObserver(&bridge);

  // Action: disable browser sign-in.
  GetLocalState()->SetInteger(prefs::kBrowserSigninPolicy,
                              static_cast<int>(BrowserSigninMode::kDisabled));

  agent()->RemoveObserver(&bridge);
}

// Tests that the browser agent monitors the kBrowserSigninPolicy pref and
// notifies its observers when it changes.
TEST_F(PolicyWatcherBrowserAgentTest, ObservesSigninAllowedByPolicy) {
  // Set the initial pref value.
  GetLocalState()->SetInteger(prefs::kBrowserSigninPolicy,
                              static_cast<int>(BrowserSigninMode::kEnabled));
  // Set up the mock observer handler.
  id mockObserver =
      OCMStrictProtocolMock(@protocol(PolicyWatcherBrowserAgentObserving));
  PolicyWatcherBrowserAgentObserverBridge bridge(mockObserver);
  agent()->AddObserver(&bridge);
  id mockHandler = OCMProtocolMock(@protocol(PolicyChangeCommands));
  agent()->Initialize(mockHandler);
  [browser()->GetCommandDispatcher()
      startDispatchingToTarget:mockHandler
                   forProtocol:@protocol(PolicyChangeCommands)];

  // Setup the expectation after the Initialize to make sure that the observers
  // are notified when the pref is updated and not during Initialize().
  OCMExpect(
      [mockObserver policyWatcherBrowserAgentNotifySignInDisabled:agent()]);

  // Action: disable browser sign-in.
  GetLocalState()->SetInteger(prefs::kBrowserSigninPolicy,
                              static_cast<int>(BrowserSigninMode::kDisabled));

  // Verify the forceSignOut command was dispatched by the browser agent.
  EXPECT_OCMOCK_VERIFY(mockObserver);

  agent()->RemoveObserver(&bridge);
}

// Tests that the pref change doesn't trigger a command if the user isn't signed
// in.
TEST_F(PolicyWatcherBrowserAgentTest, NoCommandIfNotSignedIn) {
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile_.get());
  ASSERT_FALSE(
      identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin));

  // Strict mock, will fail if a method is called.
  id mock_policy_change_handler =
      OCMStrictProtocolMock(@protocol(PolicyChangeCommands));
  agent()->Initialize(mock_policy_change_handler);

  // Action: disable browser sign-in.
  GetLocalState()->SetInteger(prefs::kBrowserSigninPolicy,
                              static_cast<int>(BrowserSigninMode::kDisabled));
}

// Tests that the pref change triggers a command if the user is signed
// in.
TEST_F(PolicyWatcherBrowserAgentTest, CommandIfSignedIn) {
  SignIn();

  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile_.get());
  ASSERT_TRUE(
      identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin));

  id mockHandler = OCMProtocolMock(@protocol(PolicyChangeCommands));
  agent()->Initialize(mockHandler);
  [browser()->GetCommandDispatcher()
      startDispatchingToTarget:mockHandler
                   forProtocol:@protocol(PolicyChangeCommands)];

  base::RunLoop run_loop;
  base::RunLoop* run_loop_ptr = &run_loop;
  OCMExpect([mockHandler showForceSignedOutPrompt]).andDo(^(NSInvocation*) {
    run_loop_ptr->Quit();
  });

  // Action: disable browser sign-in.
  GetLocalState()->SetInteger(prefs::kBrowserSigninPolicy,
                              static_cast<int>(BrowserSigninMode::kDisabled));
  run_loop.Run();

  // Verify the forceSignOut command was dispatched by the browser agent.
  EXPECT_OCMOCK_VERIFY(mockHandler);
  EXPECT_FALSE(
      identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin));
}

// Tests that the pref change doesn't trigger a command if the scene isn't
// active.
TEST_F(PolicyWatcherBrowserAgentTest, NoCommandIfNotActive) {
  scene_state_.activationLevel = SceneActivationLevelForegroundInactive;

  SignIn();

  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile_.get());
  ASSERT_TRUE(
      identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin));

  // Strict mock, will fail if a method is called.
  id mock_policy_change_handler =
      OCMStrictProtocolMock(@protocol(PolicyChangeCommands));
  agent()->Initialize(mock_policy_change_handler);

  // Action: disable browser sign-in.
  GetLocalState()->SetInteger(prefs::kBrowserSigninPolicy,
                              static_cast<int>(BrowserSigninMode::kDisabled));

  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForActionTimeout, ^bool {
        base::RunLoop().RunUntilIdle();
        return scene_state_.profileState.shouldShowForceSignOutPrompt;
      }));
  EXPECT_FALSE(
      identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin));
}

// Tests that the handler is called and the user signed out if the policy is
// updated while the app is not running.
TEST_F(PolicyWatcherBrowserAgentTest, SignOutIfPolicyChangedAtColdStart) {
  // Create another Agent from a new browser to simulate a behaviour of "the
  // pref changed in background.

  SignIn();

  // Update the pref and Sign in.
  GetLocalState()->SetInteger(prefs::kBrowserSigninPolicy,
                              static_cast<int>(BrowserSigninMode::kDisabled));

  // The SignOut will occur when the handler is set.
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile_.get());
  ASSERT_TRUE(
      identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin));

  id mockHandler = OCMProtocolMock(@protocol(PolicyChangeCommands));
  base::RunLoop run_loop;
  base::RunLoop* run_loop_ptr = &run_loop;
  OCMExpect([mockHandler showForceSignedOutPrompt]).andDo(^(NSInvocation*) {
    run_loop_ptr->Quit();
  });
  agent()->Initialize(mockHandler);
  [browser()->GetCommandDispatcher()
      startDispatchingToTarget:mockHandler
                   forProtocol:@protocol(PolicyChangeCommands)];
  run_loop.Run();

  EXPECT_OCMOCK_VERIFY(mockHandler);
  EXPECT_FALSE(
      identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin));
}

// Tests that the command to show the UI isn't sent if the authentication
// service is still signing out the user.
TEST_F(PolicyWatcherBrowserAgentTest, UINotShownWhileSignOut) {
  AuthenticationService* authentication_service =
      static_cast<AuthenticationService*>(
          AuthenticationServiceFactory::GetForProfile(profile_.get()));

  FakeSystemIdentity* identity = [FakeSystemIdentity fakeIdentity1];
  FakeSystemIdentityManager* system_identity_manager =
      FakeSystemIdentityManager::FromSystemIdentityManager(
          GetApplicationContext()->GetSystemIdentityManager());
  system_identity_manager->AddIdentity(identity);
  authentication_service->SignIn(identity,
                                 signin_metrics::AccessPoint::kStartPage);

  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile_.get());
  ASSERT_TRUE(
      identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin));

  GetLocalState()->SetInteger(prefs::kBrowserSigninPolicy,
                              static_cast<int>(BrowserSigninMode::kDisabled));

  // Strict protocol: method calls will fail until the method is stubbed.
  id mock_policy_change_handler =
      OCMStrictProtocolMock(@protocol(PolicyChangeCommands));
  agent()->Initialize(mock_policy_change_handler);
  [browser()->GetCommandDispatcher()
      startDispatchingToTarget:mock_policy_change_handler
                   forProtocol:@protocol(PolicyChangeCommands)];

  // As the SignOut callback hasn't been called yet, this shouldn't trigger a UI
  // update.
  agent()->SignInUIDismissed();

  OCMExpect([mock_policy_change_handler showForceSignedOutPrompt]);

  base::RunLoop().RunUntilIdle();
  ASSERT_FALSE(
      identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin));

  // Once the SignOut callback is executed, the command should be sent.
  EXPECT_OCMOCK_VERIFY(mock_policy_change_handler);
}

// Tests that the command to show the UI is sent when the Browser Agent is
// notified of the UI being dismissed.
TEST_F(PolicyWatcherBrowserAgentTest, CommandSentWhenUIIsDismissed) {
  SignIn();

  GetLocalState()->SetInteger(prefs::kBrowserSigninPolicy,
                              static_cast<int>(BrowserSigninMode::kDisabled));

  // Strict protocol: method calls will fail until the method is stubbed.
  id mock_policy_change_handler =
      OCMStrictProtocolMock(@protocol(PolicyChangeCommands));
  base::RunLoop run_loop;
  base::RunLoop* run_loop_ptr = &run_loop;
  OCMExpect([mock_policy_change_handler showForceSignedOutPrompt])
      .andDo(^(NSInvocation*) {
        run_loop_ptr->Quit();
      });
  agent()->Initialize(mock_policy_change_handler);
  [browser()->GetCommandDispatcher()
      startDispatchingToTarget:mock_policy_change_handler
                   forProtocol:@protocol(PolicyChangeCommands)];
  run_loop.Run();

  EXPECT_OCMOCK_VERIFY(mock_policy_change_handler);
}

// Tests that the handler is called and the alert shown as expected.
TEST_F(PolicyWatcherBrowserAgentTest, AlertIfSyncDisabledChanges) {
  // Make sure shown if off.
  auto* profile_prefs = profile_->GetPrefs();
  profile_prefs->SetBoolean(policy::policy_prefs::kSyncDisabledAlertShown,
                            false);
  profile_prefs->SetBoolean(syncer::prefs::internal::kSyncManaged, false);

  @autoreleasepool {
    id mockHandler = OCMProtocolMock(@protocol(PolicyChangeCommands));
    OCMExpect([mockHandler showSyncDisabledPrompt]);
    agent()->Initialize(mockHandler);
    [browser()->GetCommandDispatcher()
        startDispatchingToTarget:mockHandler
                     forProtocol:@protocol(PolicyChangeCommands)];
    // Update the pref.
    profile_->GetPrefs()->SetBoolean(syncer::prefs::internal::kSyncManaged,
                                     true);

    EXPECT_OCMOCK_VERIFY(mockHandler);
    EXPECT_TRUE(profile_prefs->GetBoolean(
        policy::policy_prefs::kSyncDisabledAlertShown));

    [[mockHandler reject] showSyncDisabledPrompt];

    // Update the pref.
    profile_->GetPrefs()->SetBoolean(syncer::prefs::internal::kSyncManaged,
                                     false);

    EXPECT_OCMOCK_VERIFY(mockHandler);
    EXPECT_FALSE(profile_prefs->GetBoolean(
        policy::policy_prefs::kSyncDisabledAlertShown));
  }
}

// Tests that the handler is called and the alert shown at startup as expected.
TEST_F(PolicyWatcherBrowserAgentTest, AlertIfSyncDisabledChangedAtColdStart) {
  // Make sure shown if off.
  auto* profile_prefs = profile_->GetPrefs();
  profile_prefs->SetBoolean(policy::policy_prefs::kSyncDisabledAlertShown,
                            false);
  profile_prefs->SetBoolean(syncer::prefs::internal::kSyncManaged, true);

  @autoreleasepool {
    id mockHandler = OCMProtocolMock(@protocol(PolicyChangeCommands));
    OCMExpect([mockHandler showSyncDisabledPrompt]);
    agent()->Initialize(mockHandler);
    [browser()->GetCommandDispatcher()
        startDispatchingToTarget:mockHandler
                     forProtocol:@protocol(PolicyChangeCommands)];
    base::RunLoop().RunUntilIdle();

    EXPECT_OCMOCK_VERIFY(mockHandler);
    EXPECT_TRUE(profile_prefs->GetBoolean(
        policy::policy_prefs::kSyncDisabledAlertShown));

    [[mockHandler reject] showSyncDisabledPrompt];

    // Update the pref.
    profile_->GetPrefs()->SetBoolean(syncer::prefs::internal::kSyncManaged,
                                     false);

    EXPECT_OCMOCK_VERIFY(mockHandler);
    EXPECT_FALSE(profile_prefs->GetBoolean(
        policy::policy_prefs::kSyncDisabledAlertShown));
  }
}

// Tests that restricting the primary account dispatches
// `-showRestrictAccountSignedOutPrompt` immediately when the scene is
// foreground active.
TEST_F(PolicyWatcherBrowserAgentTest,
       ShowRestrictAccountPromptImmediatelyWhenSceneActive) {
  SignIn();
  id mock_policy_change_handler =
      OCMStrictProtocolMock(@protocol(PolicyChangeCommands));
  agent()->Initialize(mock_policy_change_handler);

  OCMExpect([mock_policy_change_handler showRestrictAccountSignedOutPrompt]);
  RestrictAccountsToPatternAndWait("restricted");

  EXPECT_OCMOCK_VERIFY(mock_policy_change_handler);
  EXPECT_FALSE(
      identity_manager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));
}

// Tests that restricting the primary account while the scene is not foreground
// active defers `-showRestrictAccountSignedOutPrompt` until the scene reaches
// `SceneActivationLevelForegroundActive`, and only shows it once.
TEST_F(PolicyWatcherBrowserAgentTest,
       DeferRestrictAccountPromptUntilSceneBecomesActive) {
  scene_state_.activationLevel = SceneActivationLevelBackground;
  SignIn();
  id mock_policy_change_handler =
      OCMStrictProtocolMock(@protocol(PolicyChangeCommands));
  agent()->Initialize(mock_policy_change_handler);

  RestrictAccountsToPatternAndWait("restricted");
  ASSERT_FALSE(
      identity_manager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));

  // Transitioning to foreground inactive must still not trigger the prompt.
  scene_state_.activationLevel = SceneActivationLevelForegroundInactive;

  // Transitioning to foreground active dispatches the prompt once.
  OCMExpect([mock_policy_change_handler showRestrictAccountSignedOutPrompt]);
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  EXPECT_OCMOCK_VERIFY(mock_policy_change_handler);

  // Subsequent activation transitions must not re-show the prompt.
  scene_state_.activationLevel = SceneActivationLevelBackground;
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  EXPECT_OCMOCK_VERIFY(mock_policy_change_handler);
}

// Tests that when the primary account was restricted before `Initialize` runs
// while the scene is foreground inactive and UI is not yet enabled (such as
// during cold start), `-showRestrictAccountSignedOutPrompt` is deferred until
// both UI is enabled and the scene becomes foreground active.
TEST_F(PolicyWatcherBrowserAgentTest,
       DeferRestrictAccountPromptAtColdStartUntilSceneBecomesActive) {
  scene_state_.UIEnabled = NO;
  scene_state_.activationLevel = SceneActivationLevelForegroundInactive;
  SignIn();

  RestrictAccountsToPatternAndWait("restricted");
  ASSERT_FALSE(
      identity_manager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));

  id mock_policy_change_handler =
      OCMStrictProtocolMock(@protocol(PolicyChangeCommands));
  agent()->Initialize(mock_policy_change_handler);

  // Enabling UI while still foreground inactive must not trigger the prompt.
  scene_state_.UIEnabled = YES;
  OCMExpect([mock_policy_change_handler showRestrictAccountSignedOutPrompt]);
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  EXPECT_OCMOCK_VERIFY(mock_policy_change_handler);
}

// Tests that when the primary account was restricted before `Initialize` runs
// while the scene is already foreground active but UI is not yet enabled (such
// as during cold start before `-createInitialUI:` completes),
// `-showRestrictAccountSignedOutPrompt` is deferred until `UIEnabled` becomes
// YES, and only shown once.
TEST_F(PolicyWatcherBrowserAgentTest,
       DeferRestrictAccountPromptAtColdStartUntilUIEnabled) {
  scene_state_.UIEnabled = NO;
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  SignIn();

  RestrictAccountsToPatternAndWait("restricted");
  ASSERT_FALSE(
      identity_manager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));

  id mock_policy_change_handler =
      OCMStrictProtocolMock(@protocol(PolicyChangeCommands));
  agent()->Initialize(mock_policy_change_handler);

  OCMExpect([mock_policy_change_handler showRestrictAccountSignedOutPrompt]);
  scene_state_.UIEnabled = YES;
  EXPECT_OCMOCK_VERIFY(mock_policy_change_handler);

  // Subsequent activation transitions must not re-show the prompt.
  scene_state_.activationLevel = SceneActivationLevelBackground;
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  EXPECT_OCMOCK_VERIFY(mock_policy_change_handler);
}

// Tests that a deferred restrict-account prompt is skipped if the user signs
// in with an allowed account before the scene becomes foreground active.
TEST_F(PolicyWatcherBrowserAgentTest,
       SkipDeferredRestrictAccountPromptWhenSignedInBeforeSceneBecomesActive) {
  scene_state_.activationLevel = SceneActivationLevelBackground;
  SignIn([FakeSystemIdentity fakeIdentity1]);
  id mock_policy_change_handler =
      OCMStrictProtocolMock(@protocol(PolicyChangeCommands));
  agent()->Initialize(mock_policy_change_handler);

  RestrictAccountsToPatternAndWait("foo2@gmail.com");
  ASSERT_FALSE(
      identity_manager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));

  SignIn([FakeSystemIdentity fakeIdentity2]);
  ASSERT_TRUE(
      identity_manager()->HasPrimaryAccount(signin::ConsentLevel::kSignin));

  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  EXPECT_OCMOCK_VERIFY(mock_policy_change_handler);
}

// Tests that disabling the backup-allowed preference marks the app container
// directories as excluded from backup, and enabling the preference clears this
// exclusion.
TEST_F(PolicyWatcherBrowserAgentTest, BackupPreventionChanged) {
  id mockHandler = OCMProtocolMock(@protocol(PolicyChangeCommands));
  agent()->Initialize(mockHandler);
  base::FilePath library_dir = base::apple::GetUserLibraryPath();
  base::FilePath documents_dir = base::apple::GetUserDocumentPath();

  // Ensure that backups are allowed initially.
  ASSERT_TRUE(base::apple::ClearBackupExclusion(library_dir));
  ASSERT_TRUE(base::apple::ClearBackupExclusion(documents_dir));

  // Disallow backups.
  profile_->GetPrefs()->SetBoolean(prefs::kAllowChromeDataInBackups, false);
  task_environment_.RunUntilIdle();
  EXPECT_TRUE(base::apple::GetBackupExclusion(library_dir));
  EXPECT_TRUE(base::apple::GetBackupExclusion(documents_dir));

  // Allow backups.
  profile_->GetPrefs()->SetBoolean(prefs::kAllowChromeDataInBackups, true);
  task_environment_.RunUntilIdle();
  EXPECT_FALSE(base::apple::GetBackupExclusion(library_dir));
  EXPECT_FALSE(base::apple::GetBackupExclusion(documents_dir));
}

// Tests that disabling the backup-allowed preference marks the app container
// as excluded from backup at startup.
TEST_F(PolicyWatcherBrowserAgentTest, BackupDisallowedAtColdStart) {
  base::FilePath library_dir = base::apple::GetUserLibraryPath();
  base::FilePath documents_dir = base::apple::GetUserDocumentPath();

  // Ensure that backups are allowed initially.
  ASSERT_TRUE(base::apple::ClearBackupExclusion(library_dir));
  ASSERT_TRUE(base::apple::ClearBackupExclusion(documents_dir));

  // Disallow backups
  profile_->GetPrefs()->SetBoolean(prefs::kAllowChromeDataInBackups, false);

  id mockHandler = OCMProtocolMock(@protocol(PolicyChangeCommands));
  agent()->Initialize(mockHandler);
  task_environment_.RunUntilIdle();
  EXPECT_TRUE(base::apple::GetBackupExclusion(library_dir));
  EXPECT_TRUE(base::apple::GetBackupExclusion(documents_dir));
}

// Tests that enabling the backup-allowed preference marks the app container
// as no longer excluded from backup at startup.
TEST_F(PolicyWatcherBrowserAgentTest, BackupAllowedAtColdStart) {
  base::FilePath library_dir = base::apple::GetUserLibraryPath();
  base::FilePath documents_dir = base::apple::GetUserDocumentPath();

  // Ensure that backups are disallowed initially.
  ASSERT_TRUE(base::apple::SetBackupExclusion(library_dir));
  ASSERT_TRUE(base::apple::SetBackupExclusion(documents_dir));

  // Allow backups
  profile_->GetPrefs()->SetBoolean(prefs::kAllowChromeDataInBackups, true);

  id mockHandler = OCMProtocolMock(@protocol(PolicyChangeCommands));
  agent()->Initialize(mockHandler);
  task_environment_.RunUntilIdle();
  EXPECT_FALSE(base::apple::GetBackupExclusion(library_dir));
  EXPECT_FALSE(base::apple::GetBackupExclusion(documents_dir));
}

// Tests that app group container directories are excluded from backup when
// backups are disallowed and un-excluded when backups are allowed, while
// non-existent paths are skipped.
TEST_F(PolicyWatcherBrowserAgentTest, AppGroupContainerBackupExclusion) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath existing_app_group_dir =
      temp_dir.GetPath().Append(FILE_PATH_LITERAL("AppGroup"));
  ASSERT_TRUE(base::CreateDirectory(existing_app_group_dir));

  base::FilePath non_existent_app_group_dir =
      temp_dir.GetPath().Append(FILE_PATH_LITERAL("NonExistentGroup"));

  std::vector<base::FilePath> test_paths = {existing_app_group_dir,
                                            non_existent_app_group_dir};
  PolicyWatcherBrowserAgent::SetAppGroupPathsForTesting(&test_paths);

  // Ensure that backups are allowed initially.
  ASSERT_TRUE(base::apple::ClearBackupExclusion(existing_app_group_dir));

  id mockHandler = OCMProtocolMock(@protocol(PolicyChangeCommands));
  agent()->Initialize(mockHandler);

  // Disallow backups.
  profile_->GetPrefs()->SetBoolean(prefs::kAllowChromeDataInBackups, false);
  base::ThreadPoolInstance::Get()->FlushForTesting();
  EXPECT_TRUE(base::apple::GetBackupExclusion(existing_app_group_dir));
  EXPECT_FALSE(base::PathExists(non_existent_app_group_dir));

  // Allow backups.
  profile_->GetPrefs()->SetBoolean(prefs::kAllowChromeDataInBackups, true);
  base::ThreadPoolInstance::Get()->FlushForTesting();
  EXPECT_FALSE(base::apple::GetBackupExclusion(existing_app_group_dir));
  EXPECT_FALSE(base::PathExists(non_existent_app_group_dir));

  PolicyWatcherBrowserAgent::SetAppGroupPathsForTesting(nullptr);
}
