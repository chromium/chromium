// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/shared/coordinator/scene/scene_delegate.h"

#import <UIKit/UIKit.h>

#import "base/check_op.h"
#import "ios/chrome/app/application_delegate/app_state.h"
#import "ios/chrome/app/main_application_delegate.h"
#import "ios/chrome/browser/shared/coordinator/scene/chrome_connection_options.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/test/app/uikit_test_util.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"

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

    // Attach the window to the UIWindowScene before connecting the
    // scene as this is how UIKit uses the UIWindowSceneDelegate.
    UIWindow* window = delegate_.window;
    window.windowScene = scene_;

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
      [delegate_ sceneDidDisconnect:scene_];
      delegate_.window.windowScene = nil;
      delegate_ = nil;
      scene_ = nil;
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
