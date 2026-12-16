// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/push_notification/coordinator/notifications_opt_in_coordinator.h"

#import <UIKit/UIKit.h>

#import <memory>
#import <utility>

#import "base/functional/bind.h"
#import "base/memory/raw_ptr.h"
#import "base/test/ios/wait_util.h"
#import "ios/chrome/app/profile/profile_state.h"
#import "ios/chrome/browser/push_notification/ui/notifications_opt_in_presenter.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_manager_ios.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/signin/model/fake_system_identity.h"
#import "ios/chrome/browser/signin/model/fake_system_identity_manager.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/sync/model/test_sync_service_utils.h"
#import "ios/chrome/test/app/uikit_test_util.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

class NotificationsOptInCoordinatorTest : public PlatformTest {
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

    profile_state_ = [[ProfileState alloc] initWithAppState:nil];
    scene_state_ = [[SceneState alloc] init];
    scene_state_.profileState = profile_state_;
    browser_ = std::make_unique<TestBrowser>(profile_, scene_state_);

    FakeSystemIdentityManager::FromSystemIdentityManager(
        GetApplicationContext()->GetSystemIdentityManager())
        ->AddIdentity([FakeSystemIdentity fakeIdentity1]);

    window_ = [[UIWindow alloc]
        initWithWindowScene:chrome_test_util::GetAnyWindowScene()];
    window_.rootViewController = [[UIViewController alloc] init];
    [window_ makeKeyAndVisible];

    coordinator_ = [[NotificationsOptInCoordinator alloc]
        initWithBaseViewController:window_.rootViewController
                           browser:browser_.get()];
    [coordinator_ start];
  }

  void TearDown() override {
    [coordinator_ stop];
    coordinator_ = nil;
    browser_.reset();
    window_.hidden = YES;
    window_ = nil;
    scene_state_ = nil;
    profile_state_ = nil;
    profile_ = nullptr;
    PlatformTest::TearDown();
  }

  // Returns the notifications opt-in screen, once it is presented.
  UIViewController* OptInViewController() {
    UIViewController* root_view_controller = window_.rootViewController;
    EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
        base::test::ios::kWaitForUIElementTimeout, ^bool {
          return root_view_controller.presentedViewController != nil;
        }));
    return root_view_controller.presentedViewController;
  }

  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  TestProfileManagerIOS profile_manager_;
  raw_ptr<TestProfileIOS> profile_ = nullptr;
  // Must outlive `scene_state_`.
  ProfileState* profile_state_ = nil;
  // Must outlive `browser_`.
  SceneState* scene_state_ = nil;
  std::unique_ptr<TestBrowser> browser_;
  // Hosts the base view controller of `coordinator_`.
  UIWindow* window_ = nil;
  // Declared last so it is destroyed first.
  NotificationsOptInCoordinator* coordinator_ = nil;
};

// Tests that the sign-in is presented on top of the opt-in screen, and that
// stopping the coordinator stops the sign-in.
TEST_F(NotificationsOptInCoordinatorTest, PresentSigninOnTopOfOptInScreen) {
  UIViewController* opt_in_view_controller = OptInViewController();
  ASSERT_TRUE(opt_in_view_controller);

  [static_cast<id<NotificationsOptInPresenter>>(coordinator_) presentSignIn];
  EXPECT_TRUE(scene_state_.signinInProgress);
  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForUIElementTimeout, ^bool {
        return opt_in_view_controller.presentedViewController != nil;
      }));

  [coordinator_ stop];
  coordinator_ = nil;
  EXPECT_FALSE(scene_state_.signinInProgress);
}
