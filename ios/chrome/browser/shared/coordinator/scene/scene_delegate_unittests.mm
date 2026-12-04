// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/shared/coordinator/scene/scene_delegate.h"

#import <UIKit/UIKit.h>

#import "base/check_op.h"
#import "base/test/scoped_feature_list.h"
#import "ios/chrome/app/application_delegate/app_state.h"
#import "ios/chrome/app/main_application_delegate.h"
#import "ios/chrome/browser/shared/coordinator/scene/chrome_connection_options.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_activation_level.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state_observer.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/test/app/uikit_test_util.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"

// Observer that records `window.rootViewController` when `SceneState`
// transitions to `SceneActivationLevelDisconnected`.
@interface SceneDisconnectTestObserver : NSObject <SceneStateObserver>

// Whether `SceneActivationLevelDisconnected` was observed.
@property(nonatomic, readonly) BOOL hasObservedDisconnect;

// Value of `sceneState.window.rootViewController` when
// `-sceneState:transitionedToActivationLevel:` was called for
// `SceneActivationLevelDisconnected`.
@property(nonatomic, readonly) UIViewController* rootViewControllerAtDisconnect;

@end

@implementation SceneDisconnectTestObserver

#pragma mark - SceneStateObserver

- (void)sceneState:(SceneState*)sceneState
    transitionedToActivationLevel:(SceneActivationLevel)level {
  if (level == SceneActivationLevelDisconnected) {
    _hasObservedDisconnect = YES;
    _rootViewControllerAtDisconnect = sceneState.window.rootViewController;
  }
}

@end

namespace {

// Helper installing a mock `MainApplicationDelegate` as the delegate for the
// shared UIApplication instance and restoring the original delegate in its
// destructor.
class ScopedMainApplicationDelegateInstaller {
 public:
  using Self = ScopedMainApplicationDelegateInstaller;

  ScopedMainApplicationDelegateInstaller()
      : application_([UIApplication sharedApplication]),
        previous_delegate_(application_.delegate) {
    AppState* app_state = [[AppState alloc] initWithStartupInformation:nil];
    mock_delegate_ = OCMClassMock([MainApplicationDelegate class]);
    OCMStub([mock_delegate_ appState]).andReturn(app_state);
    application_.delegate = mock_delegate_;
  }

  ScopedMainApplicationDelegateInstaller(const Self&) = delete;
  ScopedMainApplicationDelegateInstaller& operator=(const Self&) = delete;

  ~ScopedMainApplicationDelegateInstaller() {
    @autoreleasepool {
      CHECK_EQ(application_.delegate, mock_delegate_);
      application_.delegate = previous_delegate_;
    }
  }

 private:
  __strong UIApplication* application_;
  __strong id<UIApplicationDelegate> previous_delegate_;
  __strong id mock_delegate_;
};

// Helper wrapping a SceneDelegate and calling `-sceneDidDisconnect:` on
// destruction.
class ScopedSceneDelegate {
 public:
  using Self = ScopedSceneDelegate;

  explicit ScopedSceneDelegate(id options)
      : scene_(chrome_test_util::GetAnyWindowScene()),
        delegate_([[SceneDelegate alloc] init]) {
    // The test requires at least one UIWindowScene to exist.
    CHECK(scene_);

    if ([options isKindOfClass:[ChromeConnectionOptions class]]) {
      [delegate_ scene:scene_
          willConnectToSession:OCMClassMock([UISceneSession class])
                 chromeOptions:options];

    } else {
      [delegate_ scene:scene_
          willConnectToSession:OCMClassMock([UISceneSession class])
                       options:options];
    }
  }

  ScopedSceneDelegate(const Self&) = delete;
  ScopedSceneDelegate& operator=(const Self&) = delete;

  ~ScopedSceneDelegate() {
    @autoreleasepool {
      Disconnect();
      delegate_.window.windowScene = nil;
      delegate_ = nil;
      scene_ = nil;
    }
  }

  // Disconnects the scene if it is still connected. Safe to call explicitly
  // before destruction (subsequent calls are no-ops).
  void Disconnect() {
    if (delegate_.sceneState) {
      [delegate_ sceneDidDisconnect:scene_];
    }
  }

  UIWindowScene* scene() { return scene_; }

  SceneDelegate* delegate() { return delegate_; }

 private:
  __strong UIWindowScene* scene_;
  __strong SceneDelegate* delegate_;
};

}  // namespace

class SceneDelegateTest : public PlatformTest {
 public:
  SceneDelegateTest() = default;

 protected:
  // Disconnects a scene with `kClearRootViewControllerAfterSceneDisconnect` set
  // to `clear_after_disconnect`, verifying `window.rootViewController` during
  // and after the `SceneActivationLevelDisconnected` transition.
  void VerifySceneDidDisconnectOrder(bool clear_after_disconnect) {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitWithFeatureState(
        kClearRootViewControllerAfterSceneDisconnect, clear_after_disconnect);

    ScopedSceneDelegate scoped_delegate(
        OCMClassMock([UISceneConnectionOptions class]));
    UIWindow* window = scoped_delegate.delegate().window;
    UIViewController* root_view_controller = [[UIViewController alloc] init];
    window.rootViewController = root_view_controller;

    SceneDisconnectTestObserver* observer =
        [[SceneDisconnectTestObserver alloc] init];
    [scoped_delegate.delegate().sceneState addObserver:observer];

    scoped_delegate.Disconnect();

    EXPECT_TRUE(observer.hasObservedDisconnect);
    EXPECT_EQ(observer.rootViewControllerAtDisconnect,
              clear_after_disconnect ? root_view_controller : nil);
    EXPECT_EQ(window.rootViewController, nil);
    EXPECT_EQ(scoped_delegate.delegate().sceneState, nil);
  }

 private:
  ScopedMainApplicationDelegateInstaller main_application_delegate_installer_;
};

// Tests that performActionForShortcutItem sets startupHadExternalIntent.
TEST_F(SceneDelegateTest, TestShortcutSetsExternalIntent) {
  ScopedSceneDelegate scoped_delegate(
      OCMClassMock([UISceneConnectionOptions class]));

  // Initial state should be NO as `mock_options` is empty.
  ASSERT_FALSE(scoped_delegate.delegate().sceneState.startupHadExternalIntent);

  UIApplicationShortcutItem* shortcut =
      [[UIApplicationShortcutItem alloc] initWithType:@"test"
                                       localizedTitle:@"test"];

  [scoped_delegate.delegate() windowScene:scoped_delegate.scene()
             performActionForShortcutItem:shortcut
                        completionHandler:^(BOOL succeeded){
                        }];

  EXPECT_TRUE(scoped_delegate.delegate().sceneState.startupHadExternalIntent);
}

// Tests that openURLContexts sets startupHadExternalIntent.
TEST_F(SceneDelegateTest, TestOpenURLSetsExternalIntent) {
  ScopedSceneDelegate scoped_delegate(
      OCMClassMock([UISceneConnectionOptions class]));

  EXPECT_FALSE(scoped_delegate.delegate().sceneState.startupHadExternalIntent);
  [scoped_delegate.delegate() scene:scoped_delegate.scene()
                    openURLContexts:[NSSet set]];
  EXPECT_TRUE(scoped_delegate.delegate().sceneState.startupHadExternalIntent);
}

// Tests that continueUserActivity sets startupHadExternalIntent.
TEST_F(SceneDelegateTest, TestContinueActivitySetsExternalIntent) {
  ScopedSceneDelegate scoped_delegate(
      OCMClassMock([UISceneConnectionOptions class]));

  EXPECT_FALSE(scoped_delegate.delegate().sceneState.startupHadExternalIntent);
  NSUserActivity* activity =
      [[NSUserActivity alloc] initWithActivityType:@"test"];
  [scoped_delegate.delegate() scene:scoped_delegate.scene()
               continueUserActivity:activity];
  EXPECT_TRUE(scoped_delegate.delegate().sceneState.startupHadExternalIntent);
}

// Tests that connectionOptions with a shortcut during initial connection sets
// the flag.
TEST_F(SceneDelegateTest, TestInitialConnectionWithShortcutSetsIntent) {
  UIApplicationShortcutItem* shortcut =
      [[UIApplicationShortcutItem alloc] initWithType:@"test"
                                       localizedTitle:@"test"];

  id mock_options = OCMClassMock([UISceneConnectionOptions class]);
  OCMStub([mock_options shortcutItem]).andReturn(shortcut);

  ScopedSceneDelegate scoped_delegate(mock_options);

  EXPECT_TRUE(scoped_delegate.delegate().sceneState.startupHadExternalIntent);
}

// Tests that connecting with `ChromeConnectionOptions` containing a user
// activity sets `startupHadExternalIntent`.
TEST_F(SceneDelegateTest, TestInitialConnectionWithChromeOptionsSetsIntent) {
  NSUserActivity* activity =
      [[NSUserActivity alloc] initWithActivityType:@"test"];
  NSSet<NSUserActivity*>* activities = [NSSet setWithObject:activity];
  ChromeConnectionOptions* chrome_options =
      [[ChromeConnectionOptions alloc] initWithUserActivities:activities
                                                  URLContexts:nil
                                                 shortcutItem:nil];

  ScopedSceneDelegate scoped_delegate(chrome_options);

  EXPECT_TRUE(scoped_delegate.delegate().sceneState.startupHadExternalIntent);
}

// Tests that `-sceneDidDisconnect:` transitions `sceneState.activationLevel` to
// `SceneActivationLevelDisconnected` before clearing
// `window.rootViewController` when
// `kClearRootViewControllerAfterSceneDisconnect` is enabled.
TEST_F(SceneDelegateTest,
       SceneDidDisconnectClearsRootViewControllerAfterDisconnect) {
  VerifySceneDidDisconnectOrder(/*clear_after_disconnect=*/true);
}

// Tests that `-sceneDidDisconnect:` clears `window.rootViewController` before
// transitioning `sceneState.activationLevel` to
// `SceneActivationLevelDisconnected` when
// `kClearRootViewControllerAfterSceneDisconnect` is disabled.
TEST_F(SceneDelegateTest,
       SceneDidDisconnectClearsRootViewControllerBeforeDisconnect) {
  VerifySceneDidDisconnectOrder(/*clear_after_disconnect=*/false);
}
