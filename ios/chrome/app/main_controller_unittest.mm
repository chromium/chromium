// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/app/main_controller.h"

#import <UIKit/UIKit.h>

#import <optional>
#import <string>
#import <string_view>
#import <utility>

#import "base/functional/bind.h"
#import "base/functional/callback.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/task_environment.h"
#import "base/test/test_future.h"
#import "ios/chrome/app/application_delegate/app_init_stage.h"
#import "ios/chrome/app/application_delegate/app_state+Testing.h"
#import "ios/chrome/app/application_delegate/app_state.h"
#import "ios/chrome/app/application_delegate/startup_information.h"
#import "ios/chrome/app/blocking_scene_commands.h"
#import "ios/chrome/app/change_profile_commands.h"
#import "ios/chrome/app/change_profile_continuation.h"
#import "ios/chrome/app/main_application_delegate.h"
#import "ios/chrome/app/main_application_delegate_testing.h"
#import "ios/chrome/app/profile/profile_init_stage.h"
#import "ios/chrome/app/profile/profile_state.h"
#import "ios/chrome/app/profile/profile_state_test_utils.h"
#import "ios/chrome/browser/scoped_ui_blocker/ui_bundled/ui_blocker_target.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_delegate.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/model/profile/profile_attributes_storage_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_manager_ios.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

namespace {

constexpr std::string_view kSceneID = "scene_id";

// No-op continuation that invokes its completion closure immediately.
ChangeProfileContinuation NoopChangeProfileContinuation() {
  return base::BindOnce(
      [](SceneState*, base::OnceClosure closure) { std::move(closure).Run(); });
}

class MainControllerTest : public PlatformTest {
 protected:
  struct ChangeProfileTestContext {
    AppState* app_state = nil;
    ProfileState* profile_state = nil;
    UISceneSession* mock_session = nil;
    UIWindowScene* mock_scene = nil;
    SceneDelegate* mock_scene_delegate = nil;
    SceneState* initial_scene = nil;
    SceneState* reconnected_scene = nil;
  };

  MainControllerTest() { main_controller_ = [[MainController alloc] init]; }

  ~MainControllerTest() override { main_controller_ = nil; }

  // Adds a personal profile to `profile_manager_` and returns its name, or
  // `std::nullopt` if it is not registered as the personal profile.
  [[nodiscard]] std::optional<std::string> AddPersonalProfile() {
    TestProfileIOS* personal_profile =
        profile_manager_.AddProfileWithBuilder(TestProfileIOS::Builder());
    const std::string& personal_profile_name =
        personal_profile->GetProfileName();
    if (profile_manager_.GetProfileAttributesStorage()
            ->GetPersonalProfileName() != personal_profile_name) {
      return std::nullopt;
    }
    return personal_profile_name;
  }

  // Configures `main_controller_` with an `AppState` and `SceneState` instances
  // for testing `-changeProfile:forScene:reason:continuation:` on `scene_id`.
  // Returns the state objects and mocks, keeping weak-referenced objects alive
  // for the caller's scope.
  ChangeProfileTestContext SetUpChangeProfileContext(
      std::string_view scene_id) {
    main_controller_ = [[MainController alloc] init];
    ChangeProfileTestContext context;
    context.app_state =
        [[AppState alloc] initWithStartupInformation:main_controller_];
    main_controller_.appState = context.app_state;

    context.profile_state =
        [[ProfileState alloc] initWithAppState:context.app_state];
    SetProfileStateInitStage(context.profile_state,
                             ProfileInitStage::kNormalUI);

    context.mock_session = OCMClassMock([UISceneSession class]);
    context.mock_scene = OCMClassMock([UIWindowScene class]);
    context.mock_scene_delegate = OCMClassMock([SceneDelegate class]);
    OCMStub([context.mock_scene session]).andReturn(context.mock_session);
    OCMStub([context.mock_scene delegate])
        .andReturn(context.mock_scene_delegate);

    context.initial_scene = [[SceneState alloc] init];
    context.initial_scene.scene = context.mock_scene;
    context.initial_scene.sceneSessionID = scene_id;
    context.initial_scene.profileState = context.profile_state;

    context.reconnected_scene = [[SceneState alloc] init];
    context.reconnected_scene.scene = context.mock_scene;
    context.reconnected_scene.sceneSessionID = scene_id;
    context.reconnected_scene.profileState = context.profile_state;
    OCMStub([context.mock_scene_delegate sceneState])
        .andReturn(context.reconnected_scene);
    // Connect scenes before advancing to `AppInitStage::kFinal` so
    // `-[MainController appState:sceneConnected:]` does not try to attach
    // profiles on an uninitialized `MainController`.
    [context.app_state sceneStateConnected:context.initial_scene];
    [context.app_state sceneStateConnected:context.reconnected_scene];
    [context.app_state updateInitStage:AppInitStage::kFinal];

    return context;
  }

  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::MainThreadType::UI};
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  TestProfileManagerIOS profile_manager_;
  MainController* main_controller_;
};

// Tests that when `maybeSetLaunchReason:` is called with `kForeground`,
// `launchReason` is latched to `kForeground`, `isLaunchedInBackground` is NO,
// and `Startup.IOSLaunchReason` is recorded once. Subsequent background events
// do not overwrite `launchReason` or record additional samples.
TEST_F(MainControllerTest, TestForegroundLaunchBackgroundEventLater) {
  base::HistogramTester histogram_tester;
  EXPECT_FALSE([main_controller_ launchReason].has_value());
  EXPECT_FALSE([main_controller_ isLaunchedInBackground]);
  histogram_tester.ExpectTotalCount("Startup.IOSLaunchReason", 0);

  [main_controller_ maybeSetLaunchReason:IOSLaunchReason::kForeground];
  ASSERT_TRUE([main_controller_ launchReason].has_value());
  EXPECT_EQ(*[main_controller_ launchReason], IOSLaunchReason::kForeground);
  EXPECT_FALSE([main_controller_ isLaunchedInBackground]);
  histogram_tester.ExpectUniqueSample("Startup.IOSLaunchReason",
                                      IOSLaunchReason::kForeground, 1);

  // Subsequent background events should not overwrite the foreground launch
  // state or emit another sample.
  [main_controller_ maybeSetLaunchReason:IOSLaunchReason::kBackgroundRefresh];
  ASSERT_TRUE([main_controller_ launchReason].has_value());
  EXPECT_EQ(*[main_controller_ launchReason], IOSLaunchReason::kForeground);
  EXPECT_FALSE([main_controller_ isLaunchedInBackground]);
  histogram_tester.ExpectUniqueSample("Startup.IOSLaunchReason",
                                      IOSLaunchReason::kForeground, 1);
}

// Tests that when `maybeSetLaunchReason:` is called with `kPreWarming`,
// `launchReason` is latched to `kPreWarming`, `isLaunchedInBackground` returns
// NO, and `Startup.IOSLaunchReason` records `kPreWarming` once. Subsequent
// calls do not overwrite `kPreWarming`.
TEST_F(MainControllerTest, TestPreWarmingLaunchReasonLatches) {
  base::HistogramTester histogram_tester;
  EXPECT_FALSE([main_controller_ launchReason].has_value());
  EXPECT_FALSE([main_controller_ isLaunchedInBackground]);

  [main_controller_ maybeSetLaunchReason:IOSLaunchReason::kPreWarming];
  ASSERT_TRUE([main_controller_ launchReason].has_value());
  EXPECT_EQ(*[main_controller_ launchReason], IOSLaunchReason::kPreWarming);
  EXPECT_FALSE([main_controller_ isLaunchedInBackground]);
  histogram_tester.ExpectUniqueSample("Startup.IOSLaunchReason",
                                      IOSLaunchReason::kPreWarming, 1);

  // Subsequent foreground or background calls do not overwrite kPreWarming or
  // record additional samples.
  [main_controller_ maybeSetLaunchReason:IOSLaunchReason::kForeground];
  [main_controller_ maybeSetLaunchReason:IOSLaunchReason::kBackgroundRefresh];
  EXPECT_EQ(*[main_controller_ launchReason], IOSLaunchReason::kPreWarming);
  EXPECT_FALSE([main_controller_ isLaunchedInBackground]);
  histogram_tester.ExpectUniqueSample("Startup.IOSLaunchReason",
                                      IOSLaunchReason::kPreWarming, 1);
}

// Tests that when a background refresh occurs before foregrounding, the
// reported launch reason is latched to `kBackgroundRefresh`,
// `isLaunchedInBackground` returns YES, and the histogram records
// `kBackgroundRefresh` once. Subsequent foregrounding does not overwrite this
// reason.
TEST_F(MainControllerTest, TestBackgroundRefreshFollowedByForeground) {
  base::HistogramTester histogram_tester;
  EXPECT_FALSE([main_controller_ launchReason].has_value());
  EXPECT_FALSE([main_controller_ isLaunchedInBackground]);

  [main_controller_ maybeSetLaunchReason:IOSLaunchReason::kBackgroundRefresh];
  ASSERT_TRUE([main_controller_ launchReason].has_value());
  EXPECT_EQ(*[main_controller_ launchReason],
            IOSLaunchReason::kBackgroundRefresh);
  EXPECT_TRUE([main_controller_ isLaunchedInBackground]);
  histogram_tester.ExpectUniqueSample("Startup.IOSLaunchReason",
                                      IOSLaunchReason::kBackgroundRefresh, 1);

  // Subsequent foregrounding must not overwrite kBackgroundRefresh or record
  // additional samples.
  [main_controller_ maybeSetLaunchReason:IOSLaunchReason::kForeground];
  ASSERT_TRUE([main_controller_ launchReason].has_value());
  EXPECT_EQ(*[main_controller_ launchReason],
            IOSLaunchReason::kBackgroundRefresh);
  EXPECT_TRUE([main_controller_ isLaunchedInBackground]);
  histogram_tester.ExpectUniqueSample("Startup.IOSLaunchReason",
                                      IOSLaunchReason::kBackgroundRefresh, 1);
}

// Tests that when the app is woken to handle events for a background URL
// session, the reported launch reason is `kBackgroundURLSession`,
// `isLaunchedInBackground` returns YES, and the histogram records
// `kBackgroundURLSession`. Subsequent foregrounding does not overwrite this
// reason.
TEST_F(MainControllerTest, TestBackgroundURLSessionFollowedByForeground) {
  base::HistogramTester histogram_tester;
  MainApplicationDelegate* app_delegate =
      [[MainApplicationDelegate alloc] init];
  MainController* main_controller = app_delegate.mainController;

  // iOS wakes the app to handle background URL session events.
  base::test::TestFuture<void> completion;
  auto* completion_ptr = &completion;
  [app_delegate application:[UIApplication sharedApplication]
      handleEventsForBackgroundURLSession:@"test_session"
                        completionHandler:^{
                          completion_ptr->SetValue();
                        }];

  EXPECT_TRUE(completion.Wait());
  ASSERT_TRUE([main_controller launchReason].has_value());
  EXPECT_EQ(*[main_controller launchReason],
            IOSLaunchReason::kBackgroundURLSession);
  EXPECT_TRUE([main_controller isLaunchedInBackground]);
  histogram_tester.ExpectUniqueSample(
      "Startup.IOSLaunchReason", IOSLaunchReason::kBackgroundURLSession, 1);

  // Subsequent foregrounding does not overwrite kBackgroundURLSession.
  [main_controller maybeSetLaunchReason:IOSLaunchReason::kForeground];
  ASSERT_TRUE([main_controller launchReason].has_value());
  EXPECT_EQ(*[main_controller launchReason],
            IOSLaunchReason::kBackgroundURLSession);
  EXPECT_TRUE([main_controller isLaunchedInBackground]);
  histogram_tester.ExpectUniqueSample(
      "Startup.IOSLaunchReason", IOSLaunchReason::kBackgroundURLSession, 1);
}

// Tests that when the app is woken to handle a background remote push
// notification, the reported launch reason is `kBackgroundSilentNotification`,
// `isLaunchedInBackground` returns YES, and the histogram records
// `kBackgroundSilentNotification`. Subsequent foregrounding does not overwrite
// this reason.
TEST_F(MainControllerTest, TestRemoteNotificationFollowedByForeground) {
  base::HistogramTester histogram_tester;
  MainApplicationDelegate* app_delegate =
      [[MainApplicationDelegate alloc] init];
  MainController* main_controller = app_delegate.mainController;

  // iOS wakes the app for a background remote notification.
  base::test::TestFuture<UIBackgroundFetchResult> fetch_result;
  auto* fetch_result_ptr = &fetch_result;
  [app_delegate application:[UIApplication sharedApplication]
      didReceiveRemoteNotification:@{}
      fetchCompletionHandler:^(UIBackgroundFetchResult result) {
        fetch_result_ptr->SetValue(result);
      }];

  EXPECT_EQ(fetch_result.Get(), UIBackgroundFetchResultNoData);
  ASSERT_TRUE([main_controller launchReason].has_value());
  EXPECT_EQ(*[main_controller launchReason],
            IOSLaunchReason::kBackgroundSilentNotification);
  EXPECT_TRUE([main_controller isLaunchedInBackground]);
  histogram_tester.ExpectUniqueSample(
      "Startup.IOSLaunchReason", IOSLaunchReason::kBackgroundSilentNotification,
      1);

  // Subsequent foregrounding does not overwrite kBackgroundSilentNotification.
  [main_controller maybeSetLaunchReason:IOSLaunchReason::kForeground];
  ASSERT_TRUE([main_controller launchReason].has_value());
  EXPECT_EQ(*[main_controller launchReason],
            IOSLaunchReason::kBackgroundSilentNotification);
  EXPECT_TRUE([main_controller isLaunchedInBackground]);
  histogram_tester.ExpectUniqueSample(
      "Startup.IOSLaunchReason", IOSLaunchReason::kBackgroundSilentNotification,
      1);
}

// Tests that `activateBlockingScene:` forwards `bringBlockerToFront:` to a
// profile-scoped UI blocker associated with the requesting scene's profile.
TEST_F(MainControllerTest, TestActivateBlockingSceneProfileScoped) {
  AppState* app_state =
      [[AppState alloc] initWithStartupInformation:main_controller_];
  main_controller_.appState = app_state;

  ProfileState* profile_state =
      [[ProfileState alloc] initWithAppState:app_state];
  UIWindowScene* requesting_scene = OCMClassMock([UIWindowScene class]);
  SceneState* scene_state = [[SceneState alloc] init];
  scene_state.scene = requesting_scene;
  scene_state.profileState = profile_state;
  [app_state sceneStateConnected:scene_state];
  [profile_state sceneStateConnected:scene_state];

  id<UIBlockerTarget> blocker_target =
      OCMProtocolMock(@protocol(UIBlockerTarget));
  [profile_state incrementBlockingUICounterForTarget:blocker_target];
  ASSERT_EQ(app_state.currentUIBlocker, nil);
  ASSERT_EQ(scene_state.profileState.currentUIBlocker, blocker_target);

  OCMExpect([blocker_target bringBlockerToFront:requesting_scene]);
  [static_cast<id<BlockingSceneCommands>>(main_controller_)
      activateBlockingScene:requesting_scene];
  EXPECT_OCMOCK_VERIFY(static_cast<id>(blocker_target));

  [profile_state decrementBlockingUICounterForTarget:blocker_target];
}

// Tests that `activateBlockingScene:` forwards `bringBlockerToFront:` to an
// app-scoped UI blocker when one is present on `AppState`.
TEST_F(MainControllerTest, TestActivateBlockingSceneAppScoped) {
  AppState* app_state =
      [[AppState alloc] initWithStartupInformation:main_controller_];
  main_controller_.appState = app_state;

  UIWindowScene* requesting_scene = OCMClassMock([UIWindowScene class]);
  id<UIBlockerTarget> blocker_target =
      OCMProtocolMock(@protocol(UIBlockerTarget));
  [app_state incrementBlockingUICounterForTarget:blocker_target];
  ASSERT_EQ(app_state.currentUIBlocker, blocker_target);

  OCMExpect([blocker_target bringBlockerToFront:requesting_scene]);
  [static_cast<id<BlockingSceneCommands>>(main_controller_)
      activateBlockingScene:requesting_scene];
  EXPECT_OCMOCK_VERIFY(static_cast<id>(blocker_target));

  [app_state decrementBlockingUICounterForTarget:blocker_target];
}

// Tests that `-changeProfile:forScene:reason:continuation:` records a profile
// switch on `AppState` when switching to a different profile, regardless of
// target profile or switch reason.
TEST_F(MainControllerTest, TestChangeProfileRecordsProfileSwitch) {
  std::optional<std::string> personal_profile_name = AddPersonalProfile();
  ASSERT_TRUE(personal_profile_name.has_value());
  const std::string other_profile_name =
      profile_manager_.ReserveNewProfileName();
  const std::string third_profile_name =
      profile_manager_.ReserveNewProfileName();
  ProfileAttributesStorageIOS* storage =
      profile_manager_.GetProfileAttributesStorage();
  storage->SetProfileNameForSceneID(kSceneID, *personal_profile_name);

  struct SwitchTestCase {
    std::string target_profile;
    ChangeProfileReason reason;
  };
  const SwitchTestCase kTestCases[] = {
      {other_profile_name, ChangeProfileReason::kSwitchAccounts},
      {third_profile_name, ChangeProfileReason::kManagedAccountSignIn},
      {other_profile_name, ChangeProfileReason::kHandlePushNotification},
      {third_profile_name, ChangeProfileReason::kSwitchAccountsFromWidget},
      {other_profile_name,
       ChangeProfileReason::kSwitchAccountsFromShareExtension},
      {*personal_profile_name, ChangeProfileReason::kForGoogleOneSettings},
      {other_profile_name, ChangeProfileReason::kAuthenticationError},
      {third_profile_name, ChangeProfileReason::kProfileDeleted},
      {*personal_profile_name, ChangeProfileReason::kManagedAccountSignOut},
  };

  for (const SwitchTestCase& test_case : kTestCases) {
    SCOPED_TRACE(std::to_underlying(test_case.reason));
    ChangeProfileTestContext context = SetUpChangeProfileContext(kSceneID);
    ASSERT_FALSE(context.app_state.hasSwitchedProfile);
    [static_cast<id<ChangeProfileCommands>>(main_controller_)
        changeProfile:test_case.target_profile
             forScene:context.initial_scene
               reason:test_case.reason
         continuation:NoopChangeProfileContinuation()];
    EXPECT_TRUE(context.app_state.hasSwitchedProfile);
  }
}

// Tests that `-changeProfile:forScene:reason:continuation:` records a profile
// switch on `AppState` when the scene has no prior profile, as in
// `-deleteProfile:`, where `MarkProfileForDeletion()` clears the mapping of the
// scene before switching it to the personal profile.
TEST_F(MainControllerTest,
       TestChangeProfileRecordsProfileSwitchWhenNoPriorProfile) {
  std::optional<std::string> personal_profile_name = AddPersonalProfile();
  ASSERT_TRUE(personal_profile_name.has_value());
  ProfileAttributesStorageIOS* storage =
      profile_manager_.GetProfileAttributesStorage();

  ChangeProfileTestContext context = SetUpChangeProfileContext(kSceneID);
  ASSERT_FALSE(context.app_state.hasSwitchedProfile);

  ASSERT_TRUE(storage->GetProfileNameForSceneID(kSceneID).empty());
  [static_cast<id<ChangeProfileCommands>>(main_controller_)
      changeProfile:*personal_profile_name
           forScene:context.initial_scene
             reason:ChangeProfileReason::kProfileDeleted
       continuation:NoopChangeProfileContinuation()];
  EXPECT_TRUE(context.app_state.hasSwitchedProfile);
}

// Tests that `-changeProfile:forScene:reason:continuation:` does not record a
// profile switch on `AppState` when the target profile matches the current
// profile.
TEST_F(MainControllerTest,
       TestChangeProfileDoesNotRecordProfileSwitchWhenTargetMatchesCurrent) {
  std::optional<std::string> personal_profile_name = AddPersonalProfile();
  ASSERT_TRUE(personal_profile_name.has_value());
  ProfileAttributesStorageIOS* storage =
      profile_manager_.GetProfileAttributesStorage();
  storage->SetProfileNameForSceneID(kSceneID, *personal_profile_name);
  ChangeProfileTestContext context = SetUpChangeProfileContext(kSceneID);
  ASSERT_FALSE(context.app_state.hasSwitchedProfile);

  [static_cast<id<ChangeProfileCommands>>(main_controller_)
      changeProfile:*personal_profile_name
           forScene:context.initial_scene
             reason:ChangeProfileReason::kSwitchAccounts
       continuation:NoopChangeProfileContinuation()];
  EXPECT_FALSE(context.app_state.hasSwitchedProfile);
}

}  // namespace
