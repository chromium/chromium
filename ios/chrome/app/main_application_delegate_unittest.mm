// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/app/main_application_delegate.h"

#import <UIKit/UIKit.h>
#import <UserNotifications/UserNotifications.h>

#import "base/test/task_environment.h"
#import "ios/chrome/app/application_delegate/app_state.h"
#import "ios/chrome/app/application_delegate/metrics_mediator.h"
#import "ios/chrome/app/main_application_delegate_testing.h"
#import "ios/chrome/app/main_controller.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_manager_ios.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

namespace {

class MainApplicationDelegateTest : public PlatformTest {
 protected:
  MainApplicationDelegateTest() {
    NSUserDefaults* defaults = NSUserDefaults.standardUserDefaults;
    saved_consecutive_launches_ =
        [defaults objectForKey:metrics_mediator::
                                   kAppDidFinishLaunchingConsecutiveCallsKey];
    saved_notification_center_delegate_ =
        UNUserNotificationCenter.currentNotificationCenter.delegate;

    delegate_ = [[MainApplicationDelegate alloc] init];

    // Don't run the real startup sequence; these tests only cover how the
    // delegate reacts to scene lifecycle notifications.
    app_state_mock_ = OCMPartialMock(delegate_.appState);
    OCMStub([app_state_mock_ startInitialization]);

    main_controller_mock_ = OCMPartialMock(delegate_.mainController);

    application_mock_ = OCMPartialMock(UIApplication.sharedApplication);
  }

  ~MainApplicationDelegateTest() override {
    [application_mock_ stopMocking];
    [main_controller_mock_ stopMocking];
    [app_state_mock_ stopMocking];
    delegate_ = nil;

    UNUserNotificationCenter.currentNotificationCenter.delegate =
        saved_notification_center_delegate_;
    NSUserDefaults* defaults = NSUserDefaults.standardUserDefaults;
    NSString* key = metrics_mediator::kAppDidFinishLaunchingConsecutiveCallsKey;
    if (saved_consecutive_launches_) {
      [defaults setObject:saved_consecutive_launches_ forKey:key];
    } else {
      [defaults removeObjectForKey:key];
    }
  }

  // Returns a mock scene in `state`.
  id SceneWithActivationState(UISceneActivationState state) {
    id scene = OCMClassMock([UIScene class]);
    OCMStub([scene activationState]).andReturn(state);
    return scene;
  }

  // Makes UIApplication report `scenes` as its connected scenes. Call at most
  // once per test, since OCMock uses the first matching stub.
  void SetConnectedScenes(NSArray* scenes) {
    OCMStub([application_mock_ connectedScenes])
        .andReturn([NSSet setWithArray:scenes]);
  }

  void FinishLaunching() {
    [delegate_ application:UIApplication.sharedApplication
        didFinishLaunchingWithOptions:@{}];
  }

  void PostSceneWillConnect(id scene) {
    [NSNotificationCenter.defaultCenter
        postNotificationName:UISceneWillConnectNotification
                      object:scene];
  }

  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::MainThreadType::UI};
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  TestProfileManagerIOS profile_manager_;
  id saved_consecutive_launches_;
  id<UNUserNotificationCenterDelegate> saved_notification_center_delegate_;
  MainApplicationDelegate* delegate_;
  id app_state_mock_;
  id main_controller_mock_;
  id application_mock_;
};

// Tests that a scene connecting while no scene is in the foreground (i.e. a
// background launch, such as for background refresh) calls
// -[MainController applicationWillEnterForeground:memoryHelper:]. In that
// case no scene ever sends UISceneWillEnterForegroundNotification, so this
// call is what moves startup past AppInitStage::kBrowserBasic. Without it,
// background tasks never run. See crbug.com/40679152 and
// https://crrev.com/c/8929874.
TEST_F(MainApplicationDelegateTest,
       SceneConnectingWithNoForegroundSceneForegroundsMainController) {
  FinishLaunching();
  // A scene is unattached when UISceneWillConnectNotification is posted.
  id scene = SceneWithActivationState(UISceneActivationStateUnattached);
  SetConnectedScenes(@[ scene ]);

  OCMExpect([main_controller_mock_
      applicationWillEnterForeground:UIApplication.sharedApplication
                        memoryHelper:[OCMArg isNotNil]]);
  PostSceneWillConnect(scene);
  EXPECT_OCMOCK_VERIFY(main_controller_mock_);
}

// Tests that a scene connecting while another scene is already in the
// foreground does not foreground the app again. Together with the test above,
// this checks that the call depends on the foreground scene count.
TEST_F(MainApplicationDelegateTest,
       SceneConnectingWhileForegroundDoesNotReenterForeground) {
  FinishLaunching();
  id foreground_scene =
      SceneWithActivationState(UISceneActivationStateForegroundActive);
  id scene = SceneWithActivationState(UISceneActivationStateUnattached);
  SetConnectedScenes(@[ foreground_scene, scene ]);

  OCMReject([main_controller_mock_
      applicationWillEnterForeground:[OCMArg any]
                        memoryHelper:[OCMArg any]]);
  PostSceneWillConnect(scene);
  EXPECT_OCMOCK_VERIFY(main_controller_mock_);
}

}  // namespace
