// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/shared/coordinator/scene/task_updater_scene_agent.h"

#import <string>

#import "base/test/scoped_feature_list.h"
#import "components/prefs/pref_service.h"
#import "components/signin/public/base/signin_pref_names.h"
#import "components/sync/test/test_sync_service.h"
#import "ios/chrome/app/application_delegate/app_state.h"
#import "ios/chrome/app/application_delegate/fake_startup_information.h"
#import "ios/chrome/app/profile/profile_init_stage.h"
#import "ios/chrome/app/profile/profile_state.h"
#import "ios/chrome/app/profile/profile_state_test_utils.h"
#import "ios/chrome/app/task_orchestrator.h"
#import "ios/chrome/browser/authentication/ui_bundled/signin/signin_in_progress.h"
#import "ios/chrome/browser/policy/model/policy_util.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state_observer.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/scene_ui_blocker_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/test/fake_scene_state.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_manager_ios.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/signin/model/fake_system_identity.h"
#import "ios/chrome/browser/signin/model/fake_system_identity_manager.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/sync/model/test_sync_service_utils.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

// Fake TaskOrchestrator to record calls.
@interface FakeTaskOrchestrator : TaskOrchestrator
@property(nonatomic, assign) TaskExecutionStage stage;
// The last scene passed to -clearTasksForScene:.
@property(nonatomic, weak) SceneState* clearedSceneState;
@end

@implementation FakeTaskOrchestrator

- (void)updateToStage:(TaskExecutionStage)stage
             forScene:(SceneState*)sceneState {
  self.stage = stage;
}

- (void)clearTasksForScene:(SceneState*)sceneState {
  self.clearedSceneState = sceneState;
}

@end

// Mimics SceneController, which observes the SceneState before the scene agents
// and tears down the UI when the scene is disconnected.
@interface FakeTeardownUISceneObserver : NSObject <SceneStateObserver>
@end

@implementation FakeTeardownUISceneObserver

- (void)sceneState:(SceneState*)sceneState
    transitionedToActivationLevel:(SceneActivationLevel)level {
  if (level == SceneActivationLevelDisconnected) {
    sceneState.UIEnabled = NO;
  }
}

@end

class TaskUpdaterSceneAgentTest : public PlatformTest {
 protected:
  TaskUpdaterSceneAgentTest() {
    ResetEnableNewStartupFlowEnabledForTesting();
    scoped_feature_list_.InitAndEnableFeature(kEnableNewStartupFlow);
    SaveEnableNewStartupFlowForNextStart();
  }

  ~TaskUpdaterSceneAgentTest() override {
    ResetEnableNewStartupFlowEnabledForTesting();
  }

  void SetUp() override {
    PlatformTest::SetUp();

    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        AuthenticationServiceFactory::GetInstance(),
        AuthenticationServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindOnce(&CreateTestSyncService));
    profile_ = profile_manager_.AddProfileWithBuilder(std::move(builder));

    fake_startup_information_ = [[FakeStartupInformation alloc] init];
    app_state_ =
        [[AppState alloc] initWithStartupInformation:fake_startup_information_];

    fake_task_orchestrator_ = [[FakeTaskOrchestrator alloc] init];
    [app_state_ setValue:fake_task_orchestrator_ forKey:@"taskOrchestrator"];

    profile_state_ = [[ProfileState alloc] initWithAppState:app_state_];
    profile_state_.profile = profile_;

    id fake_scene = OCMClassMock([UIWindowScene class]);
    id fake_session = OCMClassMock([UISceneSession class]);
    OCMStub([fake_session persistentIdentifier]).andReturn(@"scene-1");
    OCMStub([fake_scene session]).andReturn(fake_session);

    scene_state_ = [[FakeSceneState alloc] initWithProfile:profile_];
    scene_state_.profileState = profile_state_;
    scene_state_.scene = fake_scene;

    agent_ = [[TaskUpdaterSceneAgent alloc] init];
    [scene_state_ addAgent:agent_];

    mock_application_ = OCMPartialMock([UIApplication sharedApplication]);
    OCMStub([mock_application_ applicationState])
        .andReturn(UIApplicationStateActive);
  }

  void TearDown() override {
    [(OCMockObject*)mock_application_ stopMocking];
    mock_application_ = nil;
    [scene_state_ shutdown];
    scene_state_ = nil;
    agent_ = nil;
    profile_state_ = nil;
    fake_task_orchestrator_ = nil;
    app_state_ = nil;
    fake_startup_information_ = nil;
    profile_ = nullptr;
    PlatformTest::TearDown();
  }

  AuthenticationService* auth_service() {
    return AuthenticationServiceFactory::GetForProfile(profile_);
  }

  signin::IdentityManager* identity_manager() {
    return IdentityManagerFactory::GetForProfile(profile_);
  }

  web::WebTaskEnvironment task_environment_;
  base::test::ScopedFeatureList scoped_feature_list_;
  IOSChromeScopedTestingLocalState local_state_;
  TestProfileManagerIOS profile_manager_;
  raw_ptr<TestProfileIOS> profile_ = nullptr;
  FakeStartupInformation* fake_startup_information_ = nil;
  AppState* app_state_ = nil;
  FakeTaskOrchestrator* fake_task_orchestrator_ = nil;
  ProfileState* profile_state_ = nil;
  FakeSceneState* scene_state_ = nil;
  TaskUpdaterSceneAgent* agent_ = nil;
  id mock_application_ = nil;
};

// Tests that TaskExecutionProfileLoaded is sent when profile is loaded.
TEST_F(TaskUpdaterSceneAgentTest, TestProfileLoaded) {
  SetProfileStateInitStage(profile_state_, ProfileInitStage::kProfileLoaded);

  EXPECT_EQ(fake_task_orchestrator_.stage,
            TaskExecutionStage::TaskExecutionProfileLoaded);
}

// Tests that TaskExecutionUIReady is sent when UI is ready.
TEST_F(TaskUpdaterSceneAgentTest, TestUIReady) {
  // Set Profile stage to Final.
  SetProfileStateInitStage(profile_state_, ProfileInitStage::kFinal);

  // UI not enabled yet.
  EXPECT_NE(fake_task_orchestrator_.stage,
            TaskExecutionStage::TaskExecutionUIReady);

  // Enable UI and ForegroundActive.
  scene_state_.UIEnabled = YES;
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;

  EXPECT_EQ(fake_task_orchestrator_.stage,
            TaskExecutionStage::TaskExecutionUIReady);
}

// Tests that TaskExecutionUIReady is NOT sent if presenting modal overlay.
TEST_F(TaskUpdaterSceneAgentTest, TestModalOverlay) {
  SetProfileStateInitStage(profile_state_, ProfileInitStage::kFinal);
  scene_state_.UIEnabled = YES;

  // Set presenting modal overlay before becoming active.
  scene_state_.uiBlockerState.presentingModalOverlay = YES;

  scene_state_.activationLevel = SceneActivationLevelForegroundActive;

  // Should NOT be ready.
  EXPECT_NE(fake_task_orchestrator_.stage,
            TaskExecutionStage::TaskExecutionUIReady);

  // Hide modal overlay.
  scene_state_.uiBlockerState.presentingModalOverlay = NO;

  EXPECT_EQ(fake_task_orchestrator_.stage,
            TaskExecutionStage::TaskExecutionUIReady);
}

// Tests that TaskExecutionUIReady is NOT sent if signin is forced by policy
// and signin is in progress.
TEST_F(TaskUpdaterSceneAgentTest, TestSigninForcedByPolicy_InProgress) {
  SetProfileStateInitStage(profile_state_, ProfileInitStage::kFinal);
  scene_state_.UIEnabled = YES;

  // Sign in an account first.
  FakeSystemIdentity* identity = [FakeSystemIdentity fakeIdentity1];
  FakeSystemIdentityManager* system_identity_manager =
      FakeSystemIdentityManager::FromSystemIdentityManager(
          GetApplicationContext()->GetSystemIdentityManager());
  system_identity_manager->AddIdentity(identity);
  auth_service()->SignIn(identity, signin_metrics::AccessPoint::kSettings);

  // Force signin by policy.
  GetApplicationContext()->GetLocalState()->SetInteger(
      prefs::kBrowserSigninPolicy,
      static_cast<int>(BrowserSigninMode::kForced));

  // Signin in progress.
  {
    std::unique_ptr<SigninInProgress> signin_in_progress =
        [scene_state_ createSigninInProgress];

    scene_state_.activationLevel = SceneActivationLevelForegroundActive;

    // Should NOT be ready because signinInProgress is YES.
    EXPECT_NE(fake_task_orchestrator_.stage,
              TaskExecutionStage::TaskExecutionUIReady);
  }

  // signin_in_progress destroyed, signinDidEnd: called.
  // Should be ready now.
  EXPECT_EQ(fake_task_orchestrator_.stage,
            TaskExecutionStage::TaskExecutionUIReady);
}

// Tests that TaskExecutionProfileLoaded is sent when UI is no longer ready.
TEST_F(TaskUpdaterSceneAgentTest, TestUIReadyResetToProfileLoaded) {
  // Set Profile stage to Final.
  SetProfileStateInitStage(profile_state_, ProfileInitStage::kFinal);

  // Enable UI and ForegroundActive.
  scene_state_.UIEnabled = YES;
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;

  // Should be UIReady.
  EXPECT_EQ(fake_task_orchestrator_.stage,
            TaskExecutionStage::TaskExecutionUIReady);

  // Simulate a background.
  scene_state_.activationLevel = SceneActivationLevelBackground;

  // Should be reset to profile loaded.
  EXPECT_EQ(fake_task_orchestrator_.stage,
            TaskExecutionStage::TaskExecutionProfileLoaded);
}

// Tests that TaskExecutionStageNone is sent when UI is no longer ready.
TEST_F(TaskUpdaterSceneAgentTest, TestUIReadyResetToStageNone) {
  // Set Profile stage to Final.
  SetProfileStateInitStage(profile_state_, ProfileInitStage::kFinal);

  // Enable UI and ForegroundActive.
  scene_state_.UIEnabled = YES;
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;

  // Should be UIReady.
  EXPECT_EQ(fake_task_orchestrator_.stage,
            TaskExecutionStage::TaskExecutionUIReady);

  // Simulate a scene disconnected.
  scene_state_.UIEnabled = NO;

  // Should be reset to None.
  EXPECT_EQ(fake_task_orchestrator_.stage,
            TaskExecutionStage::TaskExecutionStageNone);
}

// Test that TaskExecutionProfileLoaded is sent when presentingModalOverlay
// becomes YES after reaching TaskExecutionUIReady.
TEST_F(TaskUpdaterSceneAgentTest, TestUIReadyResetOnModalOverlay) {
  SetProfileStateInitStage(profile_state_, ProfileInitStage::kFinal);
  scene_state_.UIEnabled = YES;
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;

  EXPECT_EQ(fake_task_orchestrator_.stage,
            TaskExecutionStage::TaskExecutionUIReady);

  scene_state_.uiBlockerState.presentingModalOverlay = YES;
  EXPECT_EQ(fake_task_orchestrator_.stage,
            TaskExecutionStage::TaskExecutionProfileLoaded);

  scene_state_.uiBlockerState.presentingModalOverlay = NO;
  EXPECT_EQ(fake_task_orchestrator_.stage,
            TaskExecutionStage::TaskExecutionUIReady);
}

// Tests that TaskExecutionUIReady is kept when a sign-in flow that isn't forced
// by policy starts, so that UI-ready tasks interrupt it as in the legacy
// startup flow.
TEST_F(TaskUpdaterSceneAgentTest, TestUIReadyKeptOnSigninStart) {
  SetProfileStateInitStage(profile_state_, ProfileInitStage::kFinal);
  scene_state_.UIEnabled = YES;
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;

  EXPECT_EQ(fake_task_orchestrator_.stage,
            TaskExecutionStage::TaskExecutionUIReady);

  {
    std::unique_ptr<SigninInProgress> signin_in_progress =
        [scene_state_ createSigninInProgress];
    EXPECT_EQ(fake_task_orchestrator_.stage,
              TaskExecutionStage::TaskExecutionUIReady);
  }

  EXPECT_EQ(fake_task_orchestrator_.stage,
            TaskExecutionStage::TaskExecutionUIReady);
}

// Tests that TaskExecutionProfileLoaded is sent when a sign-in flow forced by
// policy starts after reaching TaskExecutionUIReady, and that
// TaskExecutionUIReady is restored when sign-in ends.
TEST_F(TaskUpdaterSceneAgentTest, TestUIReadyResetOnSigninStartForcedByPolicy) {
  SetProfileStateInitStage(profile_state_, ProfileInitStage::kFinal);
  scene_state_.UIEnabled = YES;

  // Sign in an account first, so that the forced sign-in policy doesn't block
  // the UI.
  FakeSystemIdentity* identity = [FakeSystemIdentity fakeIdentity1];
  FakeSystemIdentityManager* system_identity_manager =
      FakeSystemIdentityManager::FromSystemIdentityManager(
          GetApplicationContext()->GetSystemIdentityManager());
  system_identity_manager->AddIdentity(identity);
  auth_service()->SignIn(identity, signin_metrics::AccessPoint::kSettings);
  GetApplicationContext()->GetLocalState()->SetInteger(
      prefs::kBrowserSigninPolicy,
      static_cast<int>(BrowserSigninMode::kForced));

  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  EXPECT_EQ(fake_task_orchestrator_.stage,
            TaskExecutionStage::TaskExecutionUIReady);

  {
    std::unique_ptr<SigninInProgress> signin_in_progress =
        [scene_state_ createSigninInProgress];
    EXPECT_EQ(fake_task_orchestrator_.stage,
              TaskExecutionStage::TaskExecutionProfileLoaded);
  }

  EXPECT_EQ(fake_task_orchestrator_.stage,
            TaskExecutionStage::TaskExecutionUIReady);
}

// Tests that the tasks are cleared when a scene without UI is disconnected.
TEST_F(TaskUpdaterSceneAgentTest, TestClearTasksOnDisconnectWithoutUI) {
  SetProfileStateInitStage(profile_state_, ProfileInitStage::kProfileLoaded);

  scene_state_.activationLevel = SceneActivationLevelDisconnected;

  EXPECT_EQ(scene_state_, fake_task_orchestrator_.clearedSceneState);
}

// Tests that the tasks are cleared when a scene with UI is disconnected. The UI
// is torn down before the agent is notified of the disconnection, which stops
// the agent from observing the scene.
TEST_F(TaskUpdaterSceneAgentTest, TestClearTasksOnDisconnectWithUI) {
  FakeSceneState* scene_state =
      [[FakeSceneState alloc] initWithProfile:profile_.get()];
  scene_state.profileState = profile_state_;
  scene_state.scene = scene_state_.scene;
  FakeTeardownUISceneObserver* teardown_observer =
      [[FakeTeardownUISceneObserver alloc] init];
  [scene_state addObserver:teardown_observer];
  [scene_state addAgent:[[TaskUpdaterSceneAgent alloc] init]];

  SetProfileStateInitStage(profile_state_, ProfileInitStage::kFinal);
  scene_state.UIEnabled = YES;
  scene_state.activationLevel = SceneActivationLevelForegroundActive;
  ASSERT_EQ(fake_task_orchestrator_.stage,
            TaskExecutionStage::TaskExecutionUIReady);

  scene_state.activationLevel = SceneActivationLevelDisconnected;

  EXPECT_EQ(fake_task_orchestrator_.stage,
            TaskExecutionStage::TaskExecutionStageNone);
  EXPECT_EQ(scene_state, fake_task_orchestrator_.clearedSceneState);

  [scene_state removeObserver:teardown_observer];
  [scene_state shutdown];
}

// Tests that the tasks are not cleared when the UI is disabled while the scene
// is still connected.
TEST_F(TaskUpdaterSceneAgentTest, TestDisableUIWithoutDisconnectKeepsTasks) {
  SetProfileStateInitStage(profile_state_, ProfileInitStage::kFinal);
  scene_state_.UIEnabled = YES;
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;

  scene_state_.UIEnabled = NO;

  EXPECT_EQ(fake_task_orchestrator_.stage,
            TaskExecutionStage::TaskExecutionStageNone);
  EXPECT_EQ(nullptr, fake_task_orchestrator_.clearedSceneState);
}
