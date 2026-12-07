// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/level_up/model/level_up_scene_agent.h"

#import <UIKit/UIKit.h>

#import "base/memory/raw_ptr.h"
#import "base/metrics/user_metrics.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "components/prefs/pref_service.h"
#import "ios/chrome/app/application_delegate/app_state.h"
#import "ios/chrome/app/application_delegate/fake_startup_information.h"
#import "ios/chrome/app/profile/profile_state.h"
#import "ios/chrome/browser/content_suggestions/tips/model/tips_metrics.h"
#import "ios/chrome/browser/lens_overlay/model/lens_view_finder_metrics_recorder.h"
#import "ios/chrome/browser/level_up/model/level_up_metrics.h"
#import "ios/chrome/browser/level_up/model/level_up_service.h"
#import "ios/chrome/browser/level_up/model/level_up_service_factory.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/incognito_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/tab_grid_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/test/fake_scene_state.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/browser/browser_provider_interface.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/snackbar_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/public/snackbar/snackbar_message.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/l10n/l10n_util.h"

namespace {

class LevelUpSceneAgentTest : public PlatformTest {
 protected:
  void SetUp() override {
    scoped_feature_list_.InitAndEnableFeature(kIOSLevelUp);
    PlatformTest::SetUp();

    TestProfileIOS::Builder builder;
    profile_ = std::move(builder).Build();
    profile_->GetPrefs()->SetBoolean(prefs::kLevelUpOptIn, true);

    fake_startup_information_ = [[FakeStartupInformation alloc] init];
    app_state_ =
        [[AppState alloc] initWithStartupInformation:fake_startup_information_];

    profile_state_ = [[ProfileState alloc] initWithAppState:app_state_];
    profile_state_.profile = profile_.get();

    scene_state_ = [[FakeSceneState alloc] initWithProfile:profile_.get()];
    scene_state_.profileState = profile_state_;

    Browser* browser = scene_state_.browserProviderInterface.mainBrowser;
    mock_snackbar_handler_ = OCMProtocolMock(@protocol(SnackbarCommands));
    CommandDispatcher* dispatcher = browser->GetCommandDispatcher();
    [dispatcher startDispatchingToTarget:mock_snackbar_handler_
                             forProtocol:@protocol(SnackbarCommands)];

    agent_ = [[LevelUpSceneAgent alloc] init];
    [scene_state_ addAgent:agent_];

    service_ = LevelUpServiceFactory::GetForProfile(profile_.get());
  }

  void TearDown() override {
    [agent_ stopListening];
    agent_ = nil;
    [scene_state_ shutdown];
    scene_state_ = nil;
    PlatformTest::TearDown();
  }

  web::WebTaskEnvironment task_environment_;
  base::test::ScopedFeatureList scoped_feature_list_;
  std::unique_ptr<TestProfileIOS> profile_;
  FakeStartupInformation* fake_startup_information_;
  AppState* app_state_;
  ProfileState* profile_state_;
  FakeSceneState* scene_state_;
  id<SnackbarCommands> mock_snackbar_handler_;
  LevelUpSceneAgent* agent_;
  raw_ptr<LevelUpService> service_;
};

// Tests that completing a task marks it completed and does not show the
// snackbar when progress updates are disabled.
TEST_F(LevelUpSceneAgentTest,
       TestActionTriggersCompletionWithoutSnackbarWhenProgressUpdatesDisabled) {
  service_->SetUIEnabled(false);
  EXPECT_FALSE(service_->IsUIEnabled());
  EXPECT_FALSE(service_->IsTaskCompleted(TaskType::kTabGroups));

  // Simulate the scene becoming active to start listening.
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;

  // Snackbar should not be shown.
  OCMReject([mock_snackbar_handler_ showSnackbarMessage:[OCMArg any]]);

  // Record the action that should trigger kTabGroups completion.
  base::RecordAction(
      base::UserMetricsAction("MobileTabGroupUserCreatedNewGroup"));

  // Verify that the task is completed and snackbar was not shown.
  EXPECT_TRUE(service_->IsTaskCompleted(TaskType::kTabGroups));
  EXPECT_OCMOCK_VERIFY((id)mock_snackbar_handler_);
}

// Tests that completing a task marks it completed and shows the snackbar when
// progress updates are enabled.
TEST_F(LevelUpSceneAgentTest,
       TestActionTriggersCompletionWithSnackbarWhenProgressUpdatesEnabled) {
  // Progress updates are enabled by default.
  EXPECT_TRUE(service_->IsUIEnabled());
  EXPECT_FALSE(service_->IsTaskCompleted(TaskType::kTabGroups));

  // Simulate the scene becoming active to start listening.
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;

  // Snackbar should be shown.
  OCMExpect([mock_snackbar_handler_ showSnackbarMessage:[OCMArg any]]);

  // Record the action that should trigger kTabGroups completion.
  base::RecordAction(
      base::UserMetricsAction("MobileTabGroupUserCreatedNewGroup"));

  // Verify that the task is completed and snackbar was shown.
  EXPECT_TRUE(service_->IsTaskCompleted(TaskType::kTabGroups));
  EXPECT_OCMOCK_VERIFY((id)mock_snackbar_handler_);
}

// Tests that recording user actions triggers stat increments.
TEST_F(LevelUpSceneAgentTest, TestActionTriggersStatIncrement) {
  EXPECT_EQ(
      0, service_->GetStatValue(LevelUpTaskStatType::kPhotoSearchesPerformed));

  // Simulate the scene becoming active to start listening.
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;

  // Record action that should trigger photo search stat increment.
  base::RecordAction(
      base::UserMetricsAction("Mobile.LensOverlay.CameraSearch.Performed"));

  // Verify that the photo search stat is incremented.
  EXPECT_EQ(
      1, service_->GetStatValue(LevelUpTaskStatType::kPhotoSearchesPerformed));
}

// Tests that user actions do not track tasks or stats when opted out.
TEST_F(LevelUpSceneAgentTest, TestActionDoesNotTriggerTrackingWhenOptedOut) {
  profile_->GetPrefs()->SetBoolean(prefs::kLevelUpOptIn, false);
  EXPECT_FALSE(service_->IsOptedIn());

  // Simulate the scene becoming active to start listening.
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;

  // Snackbar should not be shown.
  OCMReject([mock_snackbar_handler_ showSnackbarMessage:[OCMArg any]]);

  // Record task action.
  base::RecordAction(
      base::UserMetricsAction("MobileTabGroupUserCreatedNewGroup"));

  // Verify task is not completed.
  EXPECT_FALSE(service_->IsTaskCompleted(TaskType::kTabGroups));

  // Record stat action.
  base::RecordAction(
      base::UserMetricsAction("Mobile.LensOverlay.CameraSearch.Performed"));

  // Verify stat is not incremented.
  EXPECT_EQ(
      0, service_->GetStatValue(LevelUpTaskStatType::kPhotoSearchesPerformed));

  EXPECT_OCMOCK_VERIFY((id)mock_snackbar_handler_);
}

TEST_F(LevelUpSceneAgentTest, TestAutofillActionTriggersTaskCompletion) {
  EXPECT_FALSE(service_->IsTaskCompleted(TaskType::kAutofill));

  // Simulate the scene becoming active to start listening.
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  // Record action that should trigger autofill task completion.
  base::RecordAction(
      base::UserMetricsAction(kSavePasswordsPromoDismissedAction));

  // Verify that kAutofill task is completed.
  EXPECT_TRUE(service_->IsTaskCompleted(TaskType::kAutofill));
}

// Tests that recording MobileAIModeSearchPerformed completes the kAISearch task
// and not the kGemini task.
TEST_F(LevelUpSceneAgentTest, TestAIModeSearchActionTriggersTaskCompletion) {
  EXPECT_FALSE(service_->IsTaskCompleted(TaskType::kAISearch));
  EXPECT_FALSE(service_->IsTaskCompleted(TaskType::kGemini));

  // Simulate the scene becoming active to start listening.
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;

  OCMExpect([mock_snackbar_handler_ showSnackbarMessage:[OCMArg any]]);

  // Record action that should trigger AI search task completion.
  base::RecordAction(base::UserMetricsAction("MobileAIModeSearchPerformed"));

  // Verify that kAISearch task is completed and kGemini is not.
  EXPECT_TRUE(service_->IsTaskCompleted(TaskType::kAISearch));
  EXPECT_FALSE(service_->IsTaskCompleted(TaskType::kGemini));
  EXPECT_OCMOCK_VERIFY((id)mock_snackbar_handler_);
}

// Tests that recording `Mobile.LensOverlay.CameraSearch.Performed` completes
// the `kLensCameraSearch` task, increments `kPhotoSearchesPerformed`, and shows
// the snackbar only once even if `LensViewFinderMetricsRecorder` subsequently
// records a viewfinder dismissal.
// Disabled while `kLensCameraSearch` is removed from the active task list.
TEST_F(
    LevelUpSceneAgentTest,
    DISABLED_TestLensCameraSearchActionTriggersTaskCompletionAndStatIncrement) {
  EXPECT_FALSE(service_->IsTaskCompleted(TaskType::kLensCameraSearch));
  EXPECT_EQ(
      0, service_->GetStatValue(LevelUpTaskStatType::kPhotoSearchesPerformed));

  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  LensViewFinderMetricsRecorder* metrics_recorder =
      [[LensViewFinderMetricsRecorder alloc] init];

  NSString* expected_title = l10n_util::GetNSString(
      IDS_IOS_LEVEL_UP_TASK_COMPLETED_LENS_CAMERA_SEARCH);
  OCMExpect([mock_snackbar_handler_
      showSnackbarMessage:[OCMArg checkWithBlock:^BOOL(
                                      SnackbarMessage* message) {
        return [message.title isEqualToString:expected_title];
      }]]);

  base::RecordAction(
      base::UserMetricsAction("Mobile.LensOverlay.CameraSearch.Performed"));

  EXPECT_TRUE(service_->IsTaskCompleted(TaskType::kLensCameraSearch));
  EXPECT_EQ(
      1, service_->GetStatValue(LevelUpTaskStatType::kPhotoSearchesPerformed));
  EXPECT_OCMOCK_VERIFY((id)mock_snackbar_handler_);

  // Subsequent dismiss action should not show another snackbar or increment the
  // stat.
  OCMReject([mock_snackbar_handler_ showSnackbarMessage:[OCMArg any]]);
  [metrics_recorder recordLensViewFinderDismissTapped];

  EXPECT_EQ(
      1, service_->GetStatValue(LevelUpTaskStatType::kPhotoSearchesPerformed));
  EXPECT_OCMOCK_VERIFY((id)mock_snackbar_handler_);
}

// Tests that `recordLensViewFinderDismissTapped` on
// `LensViewFinderMetricsRecorder` completes the `kLensCameraSearch` task and
// shows the snackbar without incrementing `kPhotoSearchesPerformed`, while a
// subsequent `Mobile.LensOverlay.CameraSearch.Performed` still increments the
// stat without showing a second snackbar.
// Disabled while `kLensCameraSearch` is removed from the active task list.
TEST_F(
    LevelUpSceneAgentTest,
    DISABLED_TestLensViewFinderDismissActionTriggersTaskCompletionWithoutStat) {
  EXPECT_FALSE(service_->IsTaskCompleted(TaskType::kLensCameraSearch));
  EXPECT_EQ(
      0, service_->GetStatValue(LevelUpTaskStatType::kPhotoSearchesPerformed));

  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  LensViewFinderMetricsRecorder* metrics_recorder =
      [[LensViewFinderMetricsRecorder alloc] init];

  NSString* expected_title = l10n_util::GetNSString(
      IDS_IOS_LEVEL_UP_TASK_COMPLETED_LENS_CAMERA_SEARCH);
  OCMExpect([mock_snackbar_handler_
      showSnackbarMessage:[OCMArg checkWithBlock:^BOOL(
                                      SnackbarMessage* message) {
        return [message.title isEqualToString:expected_title];
      }]]);

  [metrics_recorder recordLensViewFinderDismissTapped];

  EXPECT_TRUE(service_->IsTaskCompleted(TaskType::kLensCameraSearch));
  EXPECT_EQ(
      0, service_->GetStatValue(LevelUpTaskStatType::kPhotoSearchesPerformed));
  EXPECT_OCMOCK_VERIFY((id)mock_snackbar_handler_);

  // A subsequent camera search should still increment the stat without showing
  // a second snackbar.
  OCMReject([mock_snackbar_handler_ showSnackbarMessage:[OCMArg any]]);
  base::RecordAction(
      base::UserMetricsAction("Mobile.LensOverlay.CameraSearch.Performed"));

  EXPECT_EQ(
      1, service_->GetStatValue(LevelUpTaskStatType::kPhotoSearchesPerformed));
  EXPECT_OCMOCK_VERIFY((id)mock_snackbar_handler_);
}

// Tests that `recordLensViewFinderCameraURLOpen` on
// `LensViewFinderMetricsRecorder` completes the `kLensCameraSearch` task and
// shows the snackbar without incrementing `kPhotoSearchesPerformed`, and that
// subsequent dismiss or camera search actions do not show duplicate snackbars.
// Disabled while `kLensCameraSearch` is removed from the active task list.
TEST_F(
    LevelUpSceneAgentTest,
    DISABLED_TestLensViewFinderCameraURLOpenActionTriggersTaskCompletionWithoutStat) {
  EXPECT_FALSE(service_->IsTaskCompleted(TaskType::kLensCameraSearch));
  EXPECT_EQ(
      0, service_->GetStatValue(LevelUpTaskStatType::kPhotoSearchesPerformed));

  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  LensViewFinderMetricsRecorder* metrics_recorder =
      [[LensViewFinderMetricsRecorder alloc] init];

  NSString* expected_title = l10n_util::GetNSString(
      IDS_IOS_LEVEL_UP_TASK_COMPLETED_LENS_CAMERA_SEARCH);
  OCMExpect([mock_snackbar_handler_
      showSnackbarMessage:[OCMArg checkWithBlock:^BOOL(
                                      SnackbarMessage* message) {
        return [message.title isEqualToString:expected_title];
      }]]);

  [metrics_recorder recordLensViewFinderCameraURLOpen];

  EXPECT_TRUE(service_->IsTaskCompleted(TaskType::kLensCameraSearch));
  EXPECT_EQ(
      0, service_->GetStatValue(LevelUpTaskStatType::kPhotoSearchesPerformed));
  EXPECT_OCMOCK_VERIFY((id)mock_snackbar_handler_);

  // Dismissing the viewfinder after opening a URL should not show another
  // snackbar or increment the stat.
  OCMReject([mock_snackbar_handler_ showSnackbarMessage:[OCMArg any]]);
  [metrics_recorder recordLensViewFinderDismissTapped];

  EXPECT_EQ(
      0, service_->GetStatValue(LevelUpTaskStatType::kPhotoSearchesPerformed));
  EXPECT_OCMOCK_VERIFY((id)mock_snackbar_handler_);

  // A subsequent photo search should increment the stat without showing a
  // second snackbar.
  OCMReject([mock_snackbar_handler_ showSnackbarMessage:[OCMArg any]]);
  base::RecordAction(
      base::UserMetricsAction("Mobile.LensOverlay.CameraSearch.Performed"));

  EXPECT_EQ(
      1, service_->GetStatValue(LevelUpTaskStatType::kPhotoSearchesPerformed));
  EXPECT_OCMOCK_VERIFY((id)mock_snackbar_handler_);
}

// Tests that actions are ignored before activation and while backgrounded, and
// that cycling scene activation levels (or calling `startListening` repeatedly)
// does not register duplicate callbacks.
TEST_F(LevelUpSceneAgentTest,
       TestSceneActivationLifecycleStopsAndRestartsListeningWithoutDuplicates) {
  // Before the scene becomes foreground active, actions should be ignored.
  base::RecordAction(
      base::UserMetricsAction("MobileTabGroupUserCreatedNewGroup"));
  EXPECT_FALSE(service_->IsTaskCompleted(TaskType::kTabGroups));

  // Activate, background, and re-activate the scene, then call `startListening`
  // again to verify idempotency.
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  scene_state_.activationLevel = SceneActivationLevelBackground;
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  [agent_ startListening];

  OCMExpect([mock_snackbar_handler_ showSnackbarMessage:[OCMArg any]]);
  base::RecordAction(
      base::UserMetricsAction("MobileTabGroupUserCreatedNewGroup"));
  base::RecordAction(
      base::UserMetricsAction("Mobile.LensOverlay.CameraSearch.Performed"));

  // Stat should increment by 1 (not 2), confirming no duplicate callbacks.
  EXPECT_TRUE(service_->IsTaskCompleted(TaskType::kTabGroups));
  EXPECT_EQ(
      1, service_->GetStatValue(LevelUpTaskStatType::kPhotoSearchesPerformed));
  EXPECT_OCMOCK_VERIFY((id)mock_snackbar_handler_);

  // Transition to background and verify subsequent task and stat actions are
  // ignored.
  scene_state_.activationLevel = SceneActivationLevelBackground;
  OCMReject([mock_snackbar_handler_ showSnackbarMessage:[OCMArg any]]);
  base::RecordAction(base::UserMetricsAction("MobileAIModeSearchPerformed"));
  base::RecordAction(
      base::UserMetricsAction("Mobile.LensOverlay.CameraSearch.Performed"));

  EXPECT_FALSE(service_->IsTaskCompleted(TaskType::kAISearch));
  EXPECT_EQ(
      1, service_->GetStatValue(LevelUpTaskStatType::kPhotoSearchesPerformed));
  EXPECT_OCMOCK_VERIFY((id)mock_snackbar_handler_);
}

// Tests that transitioning to ForegroundActive records the current level when
// opted in.
TEST_F(LevelUpSceneAgentTest, RecordsCurrentLevelWhenOptedIn) {
  base::HistogramTester histogram_tester;

  scene_state_.activationLevel = SceneActivationLevelForegroundActive;

  histogram_tester.ExpectUniqueSample(kLevelUpCurrentLevelHistogram, 1, 1);
}

// Tests that transitioning to ForegroundActive does not record the current
// level when opted out.
TEST_F(LevelUpSceneAgentTest, DoesNotRecordCurrentLevelWhenOptedOut) {
  profile_->GetPrefs()->SetBoolean(prefs::kLevelUpOptIn, false);
  base::HistogramTester histogram_tester;

  scene_state_.activationLevel = SceneActivationLevelForegroundActive;

  histogram_tester.ExpectTotalCount(kLevelUpCurrentLevelHistogram, 0);
}

// Helper owning an additional profile, scene state, optional window, and agent.
struct SecondarySceneContext {
  SecondarySceneContext(AppState* app_state,
                        bool opted_in = true,
                        bool with_window = true) {
    profile = TestProfileIOS::Builder().Build();
    profile->GetPrefs()->SetBoolean(prefs::kLevelUpOptIn, opted_in);
    profile_state = [[ProfileState alloc] initWithAppState:app_state];
    profile_state.profile = profile.get();

    scene_state = [[FakeSceneState alloc] initWithProfile:profile.get()];
    scene_state.profileState = profile_state;
    if (with_window) {
      window = [[UIWindow alloc] init];
      scene_state.window = window;
    }

    mock_snackbar_handler = OCMStrictProtocolMock(@protocol(SnackbarCommands));
    [scene_state.browserProviderInterface.mainBrowser->GetCommandDispatcher()
        startDispatchingToTarget:mock_snackbar_handler
                     forProtocol:@protocol(SnackbarCommands)];

    agent = [[LevelUpSceneAgent alloc] init];
    [scene_state addAgent:agent];
    service = LevelUpServiceFactory::GetForProfile(profile.get());
  }

  ~SecondarySceneContext() {
    [agent stopListening];
    service = nullptr;
    [scene_state shutdown];
  }

  std::unique_ptr<TestProfileIOS> profile;
  ProfileState* profile_state;
  FakeSceneState* scene_state;
  UIWindow* window;
  id<SnackbarCommands> mock_snackbar_handler;
  LevelUpSceneAgent* agent;
  raw_ptr<LevelUpService> service;
};

id<SnackbarCommands> InstallStrictSnackbarHandler(FakeSceneState* scene_state) {
  id<SnackbarCommands> handler =
      OCMStrictProtocolMock(@protocol(SnackbarCommands));
  CommandDispatcher* dispatcher =
      scene_state.browserProviderInterface.mainBrowser->GetCommandDispatcher();
  [dispatcher stopDispatchingForProtocol:@protocol(SnackbarCommands)];
  [dispatcher startDispatchingToTarget:handler
                           forProtocol:@protocol(SnackbarCommands)];
  return handler;
}

void PostWindowDidBecomeKey(UIWindow* window) {
  [[NSNotificationCenter defaultCenter]
      postNotificationName:UIWindowDidBecomeKeyNotification
                    object:window];
}

UIGestureRecognizer* FindAgentGestureRecognizer(UIWindow* window,
                                                LevelUpSceneAgent* agent) {
  for (UIGestureRecognizer* recognizer in window.gestureRecognizers) {
    if (recognizer.delegate == static_cast<id>(agent)) {
      return recognizer;
    }
  }
  return nil;
}

// Tests that stats and snackbars are blocked when the current browser is
// Incognito, while tasks still complete.
TEST_F(LevelUpSceneAgentTest,
       CompletesTasksWithoutStatsOrSnackbarsInIncognitoBrowser) {
  [scene_state_
      setCurrentBrowser:scene_state_.browserProviderInterface.incognitoBrowser];
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  OCMReject([mock_snackbar_handler_ showSnackbarMessage:[OCMArg any]]);

  base::RecordAction(base::UserMetricsAction("MobileAIModeSearchPerformed"));
  base::RecordAction(
      base::UserMetricsAction("Mobile.LensOverlay.CameraSearch.Performed"));

  EXPECT_TRUE(service_->IsTaskCompleted(TaskType::kAISearch));
  EXPECT_EQ(
      0, service_->GetStatValue(LevelUpTaskStatType::kPhotoSearchesPerformed));
  EXPECT_OCMOCK_VERIFY((id)mock_snackbar_handler_);
}

// Tests that stats and snackbars are blocked in both non-empty and empty
// Incognito Tab Grid states while tasks still complete, and resume on the
// Regular page.
TEST_F(LevelUpSceneAgentTest,
       CompletesTasksWithoutStatsOrSnackbarsInIncognitoTabGrid) {
  id<SnackbarCommands> snackbar = InstallStrictSnackbarHandler(scene_state_);
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;

  // Non-empty Incognito Tab Grid (`currentBrowser` still regular).
  scene_state_.incognitoState.incognitoContentVisible = YES;
  base::RecordAction(
      base::UserMetricsAction("MobileTabGroupUserCreatedNewGroup"));
  base::RecordAction(
      base::UserMetricsAction("Mobile.LensOverlay.CameraSearch.Performed"));
  EXPECT_TRUE(service_->IsTaskCompleted(TaskType::kTabGroups));
  EXPECT_EQ(
      0, service_->GetStatValue(LevelUpTaskStatType::kPhotoSearchesPerformed));

  // Empty Incognito Tab Grid (`incognitoContentVisible` is NO).
  scene_state_.incognitoState.incognitoContentVisible = NO;
  scene_state_.tabGridState.tabGridVisible = YES;
  scene_state_.tabGridState.currentPage = TabGridPageIncognitoTabs;
  base::RecordAction(base::UserMetricsAction("MobileAIModeSearchPerformed"));
  base::RecordAction(
      base::UserMetricsAction("Mobile.LensOverlay.CameraSearch.Performed"));
  EXPECT_TRUE(service_->IsTaskCompleted(TaskType::kAISearch));
  EXPECT_EQ(
      0, service_->GetStatValue(LevelUpTaskStatType::kPhotoSearchesPerformed));

  // Switching to the Regular page resumes stats and snackbars.
  scene_state_.tabGridState.currentPage = TabGridPageRegularTabs;
  OCMExpect([snackbar showSnackbarMessage:[OCMArg any]]);
  base::RecordAction(
      base::UserMetricsAction("Mobile.LensOverlay.WebsiteSearch.Performed"));
  base::RecordAction(
      base::UserMetricsAction("Mobile.LensOverlay.CameraSearch.Performed"));
  EXPECT_TRUE(service_->IsTaskCompleted(TaskType::kLensWebsiteSearch));
  EXPECT_EQ(
      1, service_->GetStatValue(LevelUpTaskStatType::kPhotoSearchesPerformed));
  EXPECT_OCMOCK_VERIFY((id)snackbar);
}

// Tests that actions are ignored when `currentBrowser` is null or UI is
// disabled.
TEST_F(LevelUpSceneAgentTest, IgnoresActionsWhenBrowserIsNullOrUIDisabled) {
  scene_state_.UIEnabled = YES;
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  OCMReject([mock_snackbar_handler_ showSnackbarMessage:[OCMArg any]]);

  [scene_state_ setCurrentBrowser:nullptr];
  base::RecordAction(
      base::UserMetricsAction("MobileTabGroupUserCreatedNewGroup"));
  base::RecordAction(
      base::UserMetricsAction("Mobile.LensOverlay.CameraSearch.Performed"));
  EXPECT_FALSE(service_->IsTaskCompleted(TaskType::kTabGroups));
  EXPECT_EQ(
      0, service_->GetStatValue(LevelUpTaskStatType::kPhotoSearchesPerformed));

  [scene_state_
      setCurrentBrowser:scene_state_.browserProviderInterface.mainBrowser];
  scene_state_.UIEnabled = NO;
  base::RecordAction(base::UserMetricsAction("MobileAIModeSearchPerformed"));
  EXPECT_FALSE(service_->IsTaskCompleted(TaskType::kAISearch));
  EXPECT_OCMOCK_VERIFY((id)mock_snackbar_handler_);
}

// Tests that multi-scene fails closed when focus is ambiguous (initial launch
// or when a second window activates) and resumes once back to one window.
TEST_F(LevelUpSceneAgentTest, MultiSceneFailsClosedWhenFocusIsAmbiguous) {
  UIWindow* window1 = [[UIWindow alloc] init];
  scene_state_.window = window1;
  id<SnackbarCommands> snackbar1 = InstallStrictSnackbarHandler(scene_state_);
  SecondarySceneContext second(app_state_);

  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  PostWindowDidBecomeKey(window1);
  // Activating a second window clears stale focus on `window1`.
  second.scene_state.activationLevel = SceneActivationLevelForegroundActive;

  base::RecordAction(
      base::UserMetricsAction("MobileTabGroupUserCreatedNewGroup"));
  base::RecordAction(
      base::UserMetricsAction("Mobile.LensOverlay.CameraSearch.Performed"));
  EXPECT_FALSE(service_->IsTaskCompleted(TaskType::kTabGroups));
  EXPECT_FALSE(second.service->IsTaskCompleted(TaskType::kTabGroups));
  EXPECT_EQ(
      0, service_->GetStatValue(LevelUpTaskStatType::kPhotoSearchesPerformed));
  EXPECT_EQ(0, second.service->GetStatValue(
                   LevelUpTaskStatType::kPhotoSearchesPerformed));

  // Backgrounding the focused second window restores single-window handling.
  PostWindowDidBecomeKey(second.window);
  second.scene_state.activationLevel = SceneActivationLevelBackground;
  OCMExpect([snackbar1 showSnackbarMessage:[OCMArg any]]);
  base::RecordAction(
      base::UserMetricsAction("MobileTabGroupUserCreatedNewGroup"));
  EXPECT_TRUE(service_->IsTaskCompleted(TaskType::kTabGroups));
  EXPECT_FALSE(second.service->IsTaskCompleted(TaskType::kTabGroups));
  EXPECT_OCMOCK_VERIFY((id)snackbar1);
  EXPECT_OCMOCK_VERIFY((id)second.mock_snackbar_handler);
}

// Tests that key-window notifications (ignoring unrelated windows and
// windowless scenes), touches, and key presses route actions to the matching
// profile.
TEST_F(LevelUpSceneAgentTest, MultiSceneRoutesActionsToActiveWindow) {
  UIWindow* window1 = [[UIWindow alloc] init];
  scene_state_.window = window1;
  id<SnackbarCommands> snackbar1 = InstallStrictSnackbarHandler(scene_state_);
  SecondarySceneContext second(app_state_);
  SecondarySceneContext windowless(app_state_, /*opted_in=*/true,
                                   /*with_window=*/false);

  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  second.scene_state.activationLevel = SceneActivationLevelForegroundActive;
  windowless.scene_state.activationLevel = SceneActivationLevelForegroundActive;

  // Unrelated window activates no scene (including `windowless`).
  PostWindowDidBecomeKey([[UIWindow alloc] init]);
  base::RecordAction(base::UserMetricsAction("MobileAIModeSearchPerformed"));
  EXPECT_FALSE(service_->IsTaskCompleted(TaskType::kAISearch));
  EXPECT_FALSE(second.service->IsTaskCompleted(TaskType::kAISearch));
  EXPECT_FALSE(windowless.service->IsTaskCompleted(TaskType::kAISearch));

  // Key-window notification routes to `second`.
  PostWindowDidBecomeKey(second.window);
  OCMExpect([second.mock_snackbar_handler showSnackbarMessage:[OCMArg any]]);
  base::RecordAction(
      base::UserMetricsAction("MobileTabGroupUserCreatedNewGroup"));
  base::RecordAction(
      base::UserMetricsAction("Mobile.LensOverlay.CameraSearch.Performed"));
  EXPECT_FALSE(service_->IsTaskCompleted(TaskType::kTabGroups));
  EXPECT_TRUE(second.service->IsTaskCompleted(TaskType::kTabGroups));
  EXPECT_EQ(1, second.service->GetStatValue(
                   LevelUpTaskStatType::kPhotoSearchesPerformed));

  // Touch transfers focus to scene 1 without claiming the gesture.
  UIGestureRecognizer* recognizer1 =
      FindAgentGestureRecognizer(window1, agent_);
  ASSERT_NE(nil, recognizer1);
  EXPECT_FALSE([recognizer1.delegate
       gestureRecognizer:recognizer1
      shouldReceiveTouch:OCMClassMock([UITouch class])]);
  OCMExpect([snackbar1 showSnackbarMessage:[OCMArg any]]);
  base::RecordAction(
      base::UserMetricsAction("MobileTabGroupUserCreatedNewGroup"));
  EXPECT_TRUE(service_->IsTaskCompleted(TaskType::kTabGroups));

  // Key press transfers focus to scene 2 without claiming the gesture.
  UIGestureRecognizer* recognizer2 =
      FindAgentGestureRecognizer(second.window, second.agent);
  ASSERT_NE(nil, recognizer2);
  EXPECT_FALSE([recognizer2.delegate
       gestureRecognizer:recognizer2
      shouldReceivePress:OCMClassMock([UIPress class])]);
  OCMExpect([second.mock_snackbar_handler showSnackbarMessage:[OCMArg any]]);
  base::RecordAction(base::UserMetricsAction("MobileAIModeSearchPerformed"));
  EXPECT_FALSE(service_->IsTaskCompleted(TaskType::kAISearch));
  EXPECT_TRUE(second.service->IsTaskCompleted(TaskType::kAISearch));

  EXPECT_OCMOCK_VERIFY((id)snackbar1);
  EXPECT_OCMOCK_VERIFY((id)second.mock_snackbar_handler);
  EXPECT_OCMOCK_VERIFY((id)windowless.mock_snackbar_handler);
}

// Tests that an active opted-out or Incognito scene does not leak actions or
// stats to another profile's regular scene.
TEST_F(LevelUpSceneAgentTest,
       MultiSceneActiveOptedOutOrIncognitoWindowDoesNotLeak) {
  UIWindow* window1 = [[UIWindow alloc] init];
  scene_state_.window = window1;
  id<SnackbarCommands> snackbar1 = InstallStrictSnackbarHandler(scene_state_);
  SecondarySceneContext second(app_state_, /*opted_in=*/false);

  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  second.scene_state.activationLevel = SceneActivationLevelForegroundActive;
  PostWindowDidBecomeKey(second.window);

  // Opted-out active window blocks scene 1.
  base::RecordAction(
      base::UserMetricsAction("MobileTabGroupUserCreatedNewGroup"));
  EXPECT_FALSE(service_->IsTaskCompleted(TaskType::kTabGroups));
  EXPECT_FALSE(second.service->IsTaskCompleted(TaskType::kTabGroups));

  // Opted-in Incognito active window completes task only in `second` with no
  // stat or snackbar.
  second.profile->GetPrefs()->SetBoolean(prefs::kLevelUpOptIn, true);
  [second.scene_state
      setCurrentBrowser:second.scene_state.browserProviderInterface
                            .incognitoBrowser];
  base::RecordAction(base::UserMetricsAction("MobileAIModeSearchPerformed"));
  base::RecordAction(
      base::UserMetricsAction("Mobile.LensOverlay.CameraSearch.Performed"));
  EXPECT_FALSE(service_->IsTaskCompleted(TaskType::kAISearch));
  EXPECT_TRUE(second.service->IsTaskCompleted(TaskType::kAISearch));
  EXPECT_EQ(
      0, service_->GetStatValue(LevelUpTaskStatType::kPhotoSearchesPerformed));
  EXPECT_EQ(0, second.service->GetStatValue(
                   LevelUpTaskStatType::kPhotoSearchesPerformed));
  EXPECT_OCMOCK_VERIFY((id)snackbar1);
  EXPECT_OCMOCK_VERIFY((id)second.mock_snackbar_handler);
}

}  // namespace
