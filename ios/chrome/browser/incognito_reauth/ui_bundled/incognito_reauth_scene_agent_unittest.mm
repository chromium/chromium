// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/incognito_reauth/ui_bundled/incognito_reauth_scene_agent.h"

#import "base/apple/foundation_util.h"
#import "base/feature_list.h"
#import "base/functional/bind.h"
#import "base/functional/callback_helpers.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/scoped_mock_clock_override.h"
#import "base/test/test_future.h"
#import "base/time/time.h"
#import "components/prefs/testing_pref_service.h"
#import "ios/chrome/app/profile/profile_state.h"
#import "ios/chrome/browser/device_reauth/model/fake_reauthentication_service_util.h"
#import "ios/chrome/browser/device_reauth/model/reauthentication_service.h"
#import "ios/chrome/browser/device_reauth/model/reauthentication_service_factory.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_activation_level.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_controller.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/incognito_lock_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/incognito_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/test/fake_scene_state.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/browser/browser_provider_interface.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_opener.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/commands/tab_grid_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/common/ui/reauthentication/fake_reauthentication_module.h"
#import "ios/chrome/common/ui/reauthentication/reauthentication_protocol.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

namespace {

#pragma mark - IncognitoReauthSceneAgentTest

class IncognitoReauthSceneAgentTest : public PlatformTest {
 public:
  IncognitoReauthSceneAgentTest() {
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(ReauthenticationServiceFactory::GetInstance(),
                              base::BindOnce(&CreateFakeReauthService));
    profile_ = std::move(builder).Build();
    profile_state_ = [[ProfileState alloc] initWithAppState:nil];
    profile_state_.profile = profile_.get();
    fake_reauth_module_ =
        base::apple::ObjCCastStrict<FakeReauthenticationModule>(
            ReauthenticationServiceFactory::GetForProfile(profile_.get())
                ->GetReauthModule());
    scene_state_ = [[FakeSceneState alloc] initWithProfile:profile_.get()];
    scene_state_.profileState = profile_state_;
    scene_controller_ =
        [[SceneController alloc] initWithSceneState:scene_state_];
    scene_controller_mock_ = OCMPartialMock(scene_controller_);
    scene_handler_mock_ = OCMProtocolMock(@protocol(SceneCommands));
    tab_grid_commands_handler_mock_ =
        OCMProtocolMock(@protocol(TabGridCommands));
    agent_ = [[IncognitoReauthSceneAgent alloc] init];

    scene_state_.controller = scene_controller_;
    [IncognitoReauthSceneAgent registerLocalState:pref_service_.registry()];
    agent_.localState = &pref_service_;
    [scene_state_ addAgent:agent_];
    scene_state_.UIEnabled = YES;
    scene_state_.activationLevel = SceneActivationLevelForegroundInactive;
  }

  ~IncognitoReauthSceneAgentTest() override {
    EXPECT_OCMOCK_VERIFY(scene_controller_mock_);
    EXPECT_OCMOCK_VERIFY(scene_handler_mock_);
    EXPECT_OCMOCK_VERIFY(tab_grid_commands_handler_mock_);
  }

 protected:
  void SetUpTestObjects(int tab_count,
                        bool reauth_enabled,
                        bool soft_lock_feature_enabled,
                        bool soft_lock_pref_enabled) {
    Browser* browser = incognito_browser();
    for (int i = 0; i < tab_count; ++i) {
      browser->GetWebStateList()->InsertWebState(
          std::make_unique<web::FakeWebState>(),
          WebStateList::InsertionParams::AtIndex(i));
    }

    CommandDispatcher* dispatcher = browser->GetCommandDispatcher();
    [dispatcher startDispatchingToTarget:tab_grid_commands_handler_mock_
                             forProtocol:@protocol(TabGridCommands)];
    [dispatcher startDispatchingToTarget:scene_handler_mock_
                             forProtocol:@protocol(SceneCommands)];

    pref_service_.SetBoolean(prefs::kIncognitoAuthenticationSetting,
                             reauth_enabled);
    feature_list_.InitWithFeatureState(kIOSSoftLock, soft_lock_feature_enabled);
    pref_service_.SetBoolean(prefs::kIncognitoSoftLockSetting,
                             soft_lock_pref_enabled);
  }

  void SetUpTestObjects(int tab_count, bool enable_pref) {
    SetUpTestObjects(tab_count, enable_pref,
                     /*soft_lock_feature_enabled=*/false,
                     /*soft_lock_pref_enabled=*/false);
  }

  void SetUp() override {
    // Set up default fake reauth module behavior.
    fake_reauth_module_.canAttemptWithBiometrics = YES;
    fake_reauth_module_.canAttempt = YES;
    fake_reauth_module_.expectedResult = ReauthenticationResult::kSuccess;
  }

  void TearDown() override {
    @autoreleasepool {
      scene_state_.UIEnabled = NO;
      [scene_state_ shutdown];
      scene_state_ = nil;
      profile_state_ = nil;
    }
  }

  void AdvanceClock(base::TimeDelta delay) { scoped_clock_.Advance(delay); }

  void RecordCurrentTimeInPref() {
    pref_service_.SetTime(prefs::kLastBackgroundedTime, scoped_clock_.Now());
  }

  Browser* incognito_browser() {
    return scene_state_.browserProviderInterface.incognitoBrowser;
  }

  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> profile_;

  // The scene state that the agent works with.
  FakeSceneState* scene_state_;
  ProfileState* profile_state_;
  SceneController* scene_controller_;
  id scene_controller_mock_;
  FakeReauthenticationModule* fake_reauth_module_;
  id scene_handler_mock_;
  id tab_grid_commands_handler_mock_;
  // The tested agent
  IncognitoReauthSceneAgent* agent_;
  TestingPrefServiceSimple pref_service_;
  base::test::ScopedFeatureList feature_list_;
  base::ScopedMockClockOverride scoped_clock_;
};

// Test that when the feature pref is disabled, auth isn't required.
TEST_F(IncognitoReauthSceneAgentTest, PrefDisabled) {
  SetUpTestObjects(/*tab_count=*/1,
                   /*enable_pref=*/false);

  // Go foreground.
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;

  EXPECT_FALSE(scene_state_.incognitoState.authenticationRequired);
}

// Test that when the feature is enabled, we're foregrounded with some incognito
// content already present, auth is required
TEST_F(IncognitoReauthSceneAgentTest, NeedsAuth) {
  SetUpTestObjects(/*tab_count=*/1, /*enable_pref=*/true);

  // Go foreground.
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;

  EXPECT_TRUE(scene_state_.incognitoState.authenticationRequired);
}

// Test that when auth is required and is successfully performed, it's not
// required anymore.
TEST_F(IncognitoReauthSceneAgentTest, SuccessfulAuth) {
  SetUpTestObjects(/*tab_count=*/1, /*enable_pref=*/true);

  // Go foreground.
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;

  EXPECT_TRUE(scene_state_.incognitoState.authenticationRequired);

  base::test::TestFuture<BOOL> future;
  [agent_ authenticateIncognitoContentWithCompletionBlock:
              base::CallbackToBlock(future.GetRepeatingCallback())];
  EXPECT_TRUE(future.Get());

  // Auth not required
  EXPECT_FALSE(scene_state_.incognitoState.authenticationRequired);

  // Auth required after backgrounding.
  scene_state_.activationLevel = SceneActivationLevelBackground;
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  EXPECT_TRUE(scene_state_.incognitoState.authenticationRequired);
}

// Tests that authentication is still required if authentication fails.
TEST_F(IncognitoReauthSceneAgentTest, FailedSkippedAuth) {
  SetUpTestObjects(/*tab_count=*/1, /*enable_pref=*/true);

  // Go foreground.
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;

  EXPECT_TRUE(scene_state_.incognitoState.authenticationRequired);

  fake_reauth_module_.expectedResult = ReauthenticationResult::kFailure;

  base::test::TestFuture<BOOL> failure_future;
  [agent_ authenticateIncognitoContentWithCompletionBlock:
              base::CallbackToBlock(failure_future.GetRepeatingCallback())];
  EXPECT_FALSE(failure_future.Get());
  // Auth still required
  EXPECT_TRUE(scene_state_.incognitoState.authenticationRequired);

  fake_reauth_module_.expectedResult = ReauthenticationResult::kSkipped;
  base::test::TestFuture<BOOL> skipped_future;
  [agent_ authenticateIncognitoContentWithCompletionBlock:
              base::CallbackToBlock(skipped_future.GetRepeatingCallback())];
  EXPECT_FALSE(skipped_future.Get());
  // Auth still required
  EXPECT_TRUE(scene_state_.incognitoState.authenticationRequired);
}

// Test that when the feature is enabled, auth is required if we foreground
// without any incognito tabs.
TEST_F(IncognitoReauthSceneAgentTest, AuthRequiredWhenNoIncognitoTabs) {
  SetUpTestObjects(/*tab_count=*/0, /*enable_pref=*/true);

  // Go foreground.
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;

  EXPECT_TRUE(scene_state_.incognitoState.authenticationRequired);
}

// Test that when the feature is enabled, we're foregrounded with some incognito
// content already present, auth is required.
TEST_F(IncognitoReauthSceneAgentTest,
       AuthRequiredWhenNoIncognitoTabsOnForeground) {
  SetUpTestObjects(/*tab_count=*/0, /*enable_pref=*/true);

  // Go foreground.
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;

  EXPECT_TRUE(scene_state_.incognitoState.authenticationRequired);

  // Open another tab.
  incognito_browser()->GetWebStateList()->InsertWebState(
      std::make_unique<web::FakeWebState>(),
      WebStateList::InsertionParams::AtIndex(0));

  EXPECT_TRUE(scene_state_.incognitoState.authenticationRequired);
}

#pragma mark - Soft Lock tests

// Test that when both reauth and soft lock are disabled, no overlay is
// displayed.
TEST_F(IncognitoReauthSceneAgentTest, AllFeaturesDisabled) {
  SetUpTestObjects(/*tab_count=*/1,
                   /*reauth_enabled=*/false,
                   /*soft_lock_feature_enabled=*/true,
                   /*soft_lock_pref_enabled=*/false);

  // Satisfy soft lock conditions
  RecordCurrentTimeInPref();
  AdvanceClock(kIOSSoftLockBackgroundThreshold.Get());

  // Go foreground.
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;

  EXPECT_EQ(scene_state_.incognitoState.lockState, IncognitoLockState::kNone);
}

// Test that the correct overlay is displayed when both reauth and soft lock are
// enabled.
TEST_F(IncognitoReauthSceneAgentTest, AllFeaturesEnabled) {
  SetUpTestObjects(/*tab_count=*/1,
                   /*reauth_enabled=*/true,
                   /*soft_lock_feature_enabled=*/true,
                   /*soft_lock_pref_enabled=*/true);

  // Satisfy soft lock conditions
  RecordCurrentTimeInPref();
  AdvanceClock(kIOSSoftLockBackgroundThreshold.Get());

  // Go foreground.
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;

  EXPECT_EQ(scene_state_.incognitoState.lockState, IncognitoLockState::kReauth);
}

// Test that when unlock is required and is successfully performed, it's
// not required anymore.
TEST_F(IncognitoReauthSceneAgentTest, SuccessfulSoftUnlock) {
  SetUpTestObjects(/*tab_count=*/1, /*reauth_enabled=*/false,
                   /*soft_lock_feature_enabled=*/true,
                   /*soft_lock_pref_enabled=*/true);

  // Satisfy soft lock conditions
  RecordCurrentTimeInPref();
  AdvanceClock(kIOSSoftLockBackgroundThreshold.Get());

  // Go foreground.
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;

  EXPECT_TRUE(scene_state_.incognitoState.authenticationRequired);

  [agent_ authenticateIncognitoContent];

  // Auth not required
  EXPECT_FALSE(scene_state_.incognitoState.authenticationRequired);

  // Auth required after backgrounding.
  scene_state_.activationLevel = SceneActivationLevelBackground;
  AdvanceClock(kIOSSoftLockBackgroundThreshold.Get());
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  EXPECT_TRUE(scene_state_.incognitoState.authenticationRequired);
}

// Test that when soft lock is enabled, unlock isn't required if we foreground
// without any incognito tabs.
TEST_F(IncognitoReauthSceneAgentTest,
       SoftUnlockNotRequiredWhenNoIncognitoTabs) {
  SetUpTestObjects(/*tab_count=*/0, /*reauth_enabled=*/false,
                   /*soft_lock_feature_enabled=*/true,
                   /*soft_lock_pref_enabled=*/true);

  // Satisfy soft lock conditions
  RecordCurrentTimeInPref();
  AdvanceClock(kIOSSoftLockBackgroundThreshold.Get());

  // Go foreground.
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;

  EXPECT_FALSE(scene_state_.incognitoState.authenticationRequired);
}

// Test that when soft lock is enabled, we're foregrounded with some incognito
// content already present, unlock is not required.
TEST_F(IncognitoReauthSceneAgentTest,
       SoftUnlockNotRequiredWhenNoIncognitoTabsOnForeground) {
  SetUpTestObjects(/*tab_count=*/0, /*reauth_enabled=*/false,
                   /*soft_lock_feature_enabled=*/true,
                   /*soft_lock_pref_enabled=*/true);

  // Satisfy soft lock conditions
  RecordCurrentTimeInPref();
  AdvanceClock(kIOSSoftLockBackgroundThreshold.Get());

  // Go foreground.
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;

  EXPECT_FALSE(scene_state_.incognitoState.authenticationRequired);

  // Open another tab.
  incognito_browser()->GetWebStateList()->InsertWebState(
      std::make_unique<web::FakeWebState>(),
      WebStateList::InsertionParams::AtIndex(0));

  EXPECT_FALSE(scene_state_.incognitoState.authenticationRequired);
}

// Test that unlock is not required when we have not cached a value for the
// pref.
TEST_F(IncognitoReauthSceneAgentTest, SoftLockNotRequiredWithoutCachedPref) {
  SetUpTestObjects(/*tab_count=*/1, /*reauth_enabled=*/false,
                   /*soft_lock_feature_enabled=*/true,
                   /*soft_lock_pref_enabled=*/true);
  AdvanceClock(kIOSSoftLockBackgroundThreshold.Get());

  // Go foreground.
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;

  EXPECT_FALSE(scene_state_.incognitoState.authenticationRequired);
}

// Test that unlock is not required when we have saved a value for the pref,
// that is less than the threshold.
TEST_F(IncognitoReauthSceneAgentTest,
       SoftLockNotRequiredWithPrefBeforeThreshold) {
  SetUpTestObjects(/*tab_count=*/1, /*reauth_enabled=*/false,
                   /*soft_lock_feature_enabled=*/true,
                   /*soft_lock_pref_enabled=*/true);
  RecordCurrentTimeInPref();

  // Go foreground.
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;

  EXPECT_FALSE(scene_state_.incognitoState.authenticationRequired);
}

// Test that unlock is required when we have saved a value for the pref that is
// more than the threshold.
TEST_F(IncognitoReauthSceneAgentTest, SoftLockRequiredWithPrefAfterThreshold) {
  SetUpTestObjects(/*tab_count=*/1, /*reauth_enabled=*/false,
                   /*soft_lock_feature_enabled=*/true,
                   /*soft_lock_pref_enabled=*/true);

  // Satisfy soft lock conditions.
  RecordCurrentTimeInPref();
  AdvanceClock(kIOSSoftLockBackgroundThreshold.Get());

  // Go foreground.
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;

  EXPECT_TRUE(scene_state_.incognitoState.authenticationRequired);
}

// Test that unlock is not required when we background the app and foreground
// before the time threshold elapses.
TEST_F(IncognitoReauthSceneAgentTest,
       SoftLockNotRequiredWhenForegroundingBeforeThreshold) {
  SetUpTestObjects(/*tab_count=*/1, /*reauth_enabled=*/false,
                   /*soft_lock_feature_enabled=*/true,
                   /*soft_lock_pref_enabled=*/true);

  // Go background.
  scene_state_.activationLevel = SceneActivationLevelBackground;

  EXPECT_FALSE(scene_state_.incognitoState.authenticationRequired);

  // Foreground the app.
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;

  EXPECT_FALSE(scene_state_.incognitoState.authenticationRequired);
}

// Test that unlock is required when we background the app and foreground after
// the time threshold elapses.
TEST_F(IncognitoReauthSceneAgentTest,
       SoftLockRequiredWhenForegroundingAfterThreshold) {
  SetUpTestObjects(/*tab_count=*/1, /*reauth_enabled=*/false,
                   /*soft_lock_feature_enabled=*/true,
                   /*soft_lock_pref_enabled=*/true);

  // Go background.
  scene_state_.activationLevel = SceneActivationLevelBackground;

  EXPECT_FALSE(scene_state_.incognitoState.authenticationRequired);

  // Advance the clock and foreground the app.
  AdvanceClock(kIOSSoftLockBackgroundThreshold.Get());
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;

  EXPECT_TRUE(scene_state_.incognitoState.authenticationRequired);
}

// Test that when unlock is required, backgrounding and foregrounding the app
// does not unlock Incognito.
TEST_F(IncognitoReauthSceneAgentTest,
       SoftLockRequiredDoesNotResetOnBackground) {
  SetUpTestObjects(/*tab_count=*/1, /*reauth_enabled=*/false,
                   /*soft_lock_feature_enabled=*/true,
                   /*soft_lock_pref_enabled=*/true);

  // Go background.
  scene_state_.activationLevel = SceneActivationLevelBackground;

  EXPECT_FALSE(scene_state_.incognitoState.authenticationRequired);

  // Advance the clock and foreground the app.
  AdvanceClock(kIOSSoftLockBackgroundThreshold.Get());
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;

  EXPECT_TRUE(scene_state_.incognitoState.authenticationRequired);

  // Re-background and foreground
  scene_state_.activationLevel = SceneActivationLevelBackground;
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;

  EXPECT_TRUE(scene_state_.incognitoState.authenticationRequired);
}

// Test that, if the conditions are met, the screen transitions on foreground.
TEST_F(IncognitoReauthSceneAgentTest, TestScreenTransitionOnForeground) {
  SetUpTestObjects(/*tab_count=*/1,
                   /*reauth_enabled=*/true,
                   /*soft_lock_feature_enabled=*/true,
                   /*soft_lock_pref_enabled=*/false);
  // Satisfy transition conditions.
  OCMStub([scene_controller_mock_ isTabGridVisible]).andReturn(NO);
  scene_state_.incognitoState.incognitoContentVisible = YES;

  OCMExpect([scene_handler_mock_
      displayTabGridInMode:TabGridOpeningMode::kIncognito]);

  // Go foreground.
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
}

// Test that, if the conditions are met, the screen transitions on UI enabled.
TEST_F(IncognitoReauthSceneAgentTest, TestScreenTransitionOnUIEnabled) {
  SetUpTestObjects(/*tab_count=*/1,
                   /*reauth_enabled=*/true,
                   /*soft_lock_feature_enabled=*/true,
                   /*soft_lock_pref_enabled=*/false);
  // Satisfy transition conditions.
  OCMStub([scene_controller_mock_ isTabGridVisible]).andReturn(NO);
  scene_state_.UIEnabled = NO;
  scene_state_.incognitoState.incognitoContentVisible = YES;
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;

  OCMExpect([scene_handler_mock_
      displayTabGridInMode:TabGridOpeningMode::kIncognito]);

  // Enabled UI
  scene_state_.UIEnabled = YES;
}

// Test that no transition occurs when no lock surface is displayed.
TEST_F(IncognitoReauthSceneAgentTest, TestNoScreenTransitionOnNoLock) {
  SetUpTestObjects(/*tab_count=*/1,
                   /*reauth_enabled=*/false,
                   /*soft_lock_feature_enabled=*/true,
                   /*soft_lock_pref_enabled=*/false);
  OCMReject([scene_handler_mock_
      displayTabGridInMode:TabGridOpeningMode::kIncognito]);

  // Satisfy transition conditions.
  OCMStub([scene_controller_mock_ isTabGridVisible]).andReturn(NO);
  scene_state_.incognitoState.incognitoContentVisible = YES;

  // Go foreground.
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
}

// Test that no transition occurs when UI is disabled.
TEST_F(IncognitoReauthSceneAgentTest, TestNoScreenTransitionOnUIDisabled) {
  SetUpTestObjects(/*tab_count=*/1,
                   /*reauth_enabled=*/true,
                   /*soft_lock_feature_enabled=*/true,
                   /*soft_lock_pref_enabled=*/false);
  OCMReject([scene_handler_mock_
      displayTabGridInMode:TabGridOpeningMode::kIncognito]);

  // Satisfy transition conditions.
  OCMStub([scene_controller_mock_ isTabGridVisible]).andReturn(NO);
  scene_state_.UIEnabled = NO;
  scene_state_.incognitoState.incognitoContentVisible = YES;

  // Go foreground.
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
}

// Test that no transition occurs when the normal browser interface is
// displayed.
TEST_F(IncognitoReauthSceneAgentTest, TestNoScreenTransitionOnNormalInterface) {
  SetUpTestObjects(/*tab_count=*/1,
                   /*reauth_enabled=*/true,
                   /*soft_lock_feature_enabled=*/true,
                   /*soft_lock_pref_enabled=*/false);
  OCMReject([scene_handler_mock_
      displayTabGridInMode:TabGridOpeningMode::kIncognito]);

  // Satisfy transition conditions.
  OCMStub([scene_controller_mock_ isTabGridVisible]).andReturn(NO);
  scene_state_.incognitoState.incognitoContentVisible = NO;

  // Go foreground.
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
}

// Test that no transition occurs if we area already on the tab grid.
TEST_F(IncognitoReauthSceneAgentTest, TestNoScreenTransitionOnTabGrid) {
  SetUpTestObjects(/*tab_count=*/1,
                   /*reauth_enabled=*/true,
                   /*soft_lock_feature_enabled=*/true,
                   /*soft_lock_pref_enabled=*/false);
  OCMReject([scene_handler_mock_
      displayTabGridInMode:TabGridOpeningMode::kIncognito]);

  // Satisfy transition conditions.
  OCMStub([scene_controller_mock_ isTabGridVisible]).andReturn(YES);
  scene_state_.incognitoState.incognitoContentVisible = YES;

  // Go foreground.
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
}

// Test that, if the conditions are met, the screen transitions to the tab.
TEST_F(IncognitoReauthSceneAgentTest, TestScreenTransitionToTab) {
  SetUpTestObjects(/*tab_count=*/1,
                   /*reauth_enabled=*/true,
                   /*soft_lock_feature_enabled=*/true,
                   /*soft_lock_pref_enabled=*/false);
  // Satisfy transition conditions.
  OCMExpect([scene_controller_mock_ isTabGridVisible]).andReturn(NO);
  OCMExpect([scene_handler_mock_
      displayTabGridInMode:TabGridOpeningMode::kIncognito]);
  scene_state_.incognitoState.incognitoContentVisible = YES;

  // Go to foreground.
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;

  EXPECT_OCMOCK_VERIFY(scene_handler_mock_);

  // Test reverse transition, tab grid to tab.
  OCMExpect([scene_controller_mock_ isTabGridVisible]).andReturn(YES);
  OCMExpect([tab_grid_commands_handler_mock_ exitTabGrid]);

  base::test::TestFuture<BOOL> future;
  [agent_ authenticateIncognitoContentWithCompletionBlock:
              base::CallbackToBlock(future.GetRepeatingCallback())];
  EXPECT_TRUE(future.Get());
}

// Tests that, if authentication fails or is skipped, the screen does not
// transition from the tab grid back to the tab.
TEST_F(IncognitoReauthSceneAgentTest,
       TestNoScreenTransitionToTabOnFailedReauth) {
  SetUpTestObjects(/*tab_count=*/1,
                   /*reauth_enabled=*/true,
                   /*soft_lock_feature_enabled=*/true,
                   /*soft_lock_pref_enabled=*/false);
  __block BOOL tab_grid_visible = NO;
  OCMStub([scene_controller_mock_ isTabGridVisible])
      .andDo(^(NSInvocation* invocation) {
        [invocation setReturnValue:&tab_grid_visible];
      });
  OCMExpect([scene_handler_mock_
      displayTabGridInMode:TabGridOpeningMode::kIncognito]);
  scene_state_.incognitoState.incognitoContentVisible = YES;

  // Go to foreground to trigger transitioning to the Incognito tab grid.
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  EXPECT_OCMOCK_VERIFY(scene_handler_mock_);

  tab_grid_visible = YES;
  OCMReject([tab_grid_commands_handler_mock_ exitTabGrid]);

  fake_reauth_module_.expectedResult = ReauthenticationResult::kFailure;
  base::test::TestFuture<BOOL> failure_future;
  [agent_ authenticateIncognitoContentWithCompletionBlock:
              base::CallbackToBlock(failure_future.GetRepeatingCallback())];
  EXPECT_FALSE(failure_future.Get());
  EXPECT_TRUE(scene_state_.incognitoState.authenticationRequired);

  fake_reauth_module_.expectedResult = ReauthenticationResult::kSkipped;
  base::test::TestFuture<BOOL> skipped_future;
  [agent_ authenticateIncognitoContentWithCompletionBlock:
              base::CallbackToBlock(skipped_future.GetRepeatingCallback())];
  EXPECT_FALSE(skipped_future.Get());
  EXPECT_TRUE(scene_state_.incognitoState.authenticationRequired);
}

// Test that, if the conditions are not met, the screen does not transition to
// the tab.
TEST_F(IncognitoReauthSceneAgentTest, TestNoScreenTransitionToTab) {
  SetUpTestObjects(/*tab_count=*/1,
                   /*reauth_enabled=*/true,
                   /*soft_lock_feature_enabled=*/true,
                   /*soft_lock_pref_enabled=*/false);
  // Satisfy transition conditions.
  OCMStub([scene_controller_mock_ isTabGridVisible]).andReturn(YES);
  OCMReject([scene_handler_mock_
      displayTabGridInMode:TabGridOpeningMode::kIncognito]);
  scene_state_.incognitoState.incognitoContentVisible = YES;

  // Go to foreground.
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;

  EXPECT_OCMOCK_VERIFY(scene_handler_mock_);

  // Test reverse transition, tab grid to tab.
  OCMReject([tab_grid_commands_handler_mock_ exitTabGrid]);

  base::test::TestFuture<BOOL> future;
  [agent_ authenticateIncognitoContentWithCompletionBlock:
              base::CallbackToBlock(future.GetRepeatingCallback())];
  EXPECT_TRUE(future.Get());
}

// Test that soft lock is not required when Chrome was launched via an external
// intent.
TEST_F(IncognitoReauthSceneAgentTest, NoSoftLockOnExternalIntents) {
  SetUpTestObjects(/*tab_count=*/1, /*reauth_enabled=*/false,
                   /*soft_lock_feature_enabled=*/true,
                   /*soft_lock_pref_enabled=*/true);
  scene_state_.startupHadExternalIntent = YES;

  // Advance the clock and foreground the app.
  AdvanceClock(kIOSSoftLockBackgroundThreshold.Get());
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;

  EXPECT_EQ(scene_state_.incognitoState.lockState, IncognitoLockState::kNone);
}

// Test that reauth is required when Chrome was launched via an external intent.
TEST_F(IncognitoReauthSceneAgentTest, ReauthOnExternalIntents) {
  SetUpTestObjects(/*tab_count=*/1, /*reauth_enabled=*/true,
                   /*soft_lock_feature_enabled=*/true,
                   /*soft_lock_pref_enabled=*/false);
  scene_state_.startupHadExternalIntent = YES;

  // Go foreground.
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;

  EXPECT_EQ(scene_state_.incognitoState.lockState, IncognitoLockState::kReauth);
}

}  // namespace
