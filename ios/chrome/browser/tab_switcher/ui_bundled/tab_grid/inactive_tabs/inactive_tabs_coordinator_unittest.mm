// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/inactive_tabs/inactive_tabs_coordinator.h"

#import <UIKit/UIKit.h>

#import <memory>

#import "base/test/ios/wait_util.h"
#import "ios/chrome/browser/favicon/model/ios_chrome_favicon_loader_factory.h"
#import "ios/chrome/browser/favicon/model/test_favicon_loader.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/tab_grid_state.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/test/fake_web_state_list_delegate.h"
#import "ios/chrome/browser/snapshots/model/snapshot_browser_agent.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/inactive_tabs/inactive_tabs_constants.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/inactive_tabs/inactive_tabs_coordinator_delegate.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/platform_test.h"

// Fake delegate for `InactiveTabsCoordinator`.
@interface FakeInactiveTabsCoordinatorDelegate
    : NSObject <InactiveTabsCoordinatorDelegate>
@end

@implementation FakeInactiveTabsCoordinatorDelegate

- (void)inactiveTabsCoordinator:
            (InactiveTabsCoordinator*)inactiveTabsCoordinator
            didSelectItemWithID:(web::WebStateID)itemID {
}

- (void)inactiveTabsCoordinatorDidFinish:
    (InactiveTabsCoordinator*)inactiveTabsCoordinator {
}

@end

// Exposes the private method called from the user education settings
// callback, which can run after `-stop`.
@interface InactiveTabsCoordinator (Testing)
- (void)presentSettings;
@end

// Test fixture for `InactiveTabsCoordinator`.
class InactiveTabsCoordinatorTest : public PlatformTest {
 protected:
  InactiveTabsCoordinatorTest() {
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        IOSChromeFaviconLoaderFactory::GetInstance(),
        base::BindOnce(&std::make_unique<TestFaviconLoader>));
    profile_ = std::move(builder).Build();

    scene_state_ = [[SceneState alloc] init];
    browser_ = std::make_unique<TestBrowser>(
        profile_.get(), scene_state_,
        std::make_unique<FakeWebStateListDelegate>(), Browser::Type::kInactive);
    SnapshotBrowserAgent::CreateForBrowser(browser_.get());
    SnapshotBrowserAgent::FromBrowser(browser_.get())
        ->SetSessionID("session_id");

    // Prevents the user education screen from being presented when the
    // Inactive Tabs grid finishes appearing.
    NSUserDefaults* defaults = [NSUserDefaults standardUserDefaults];
    user_education_shown_once_ =
        [defaults objectForKey:kInactiveTabsUserEducationShownOnceKey];
    [defaults setBool:YES forKey:kInactiveTabsUserEducationShownOnceKey];

    base_view_controller_ = [[UIViewController alloc] init];
    delegate_ = [[FakeInactiveTabsCoordinatorDelegate alloc] init];
    coordinator_ = [[InactiveTabsCoordinator alloc]
        initWithBaseViewController:base_view_controller_
                           browser:browser_.get()
                          delegate:delegate_];
    [coordinator_ start];
  }

  ~InactiveTabsCoordinatorTest() override {
    [coordinator_ stop];
    [[NSUserDefaults standardUserDefaults]
        setObject:user_education_shown_once_
           forKey:kInactiveTabsUserEducationShownOnceKey];
  }

  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> profile_;
  SceneState* scene_state_;
  std::unique_ptr<TestBrowser> browser_;
  id user_education_shown_once_;
  UIViewController* base_view_controller_;
  FakeInactiveTabsCoordinatorDelegate* delegate_;
  InactiveTabsCoordinator* coordinator_;
};

// Tests that showing then hiding Inactive Tabs updates the tab grid state and
// cleans up the view hierarchy once the animations complete.
TEST_F(InactiveTabsCoordinatorTest, ShowThenHide) {
  [coordinator_ show];
  EXPECT_TRUE(scene_state_.tabGridState.inactiveTabsVisible);
  EXPECT_GT(base_view_controller_.view.subviews.count, 0u);

  [coordinator_ hide];
  SceneState* scene_state = scene_state_;
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForUIElementTimeout, ^bool {
        return !scene_state.tabGridState.inactiveTabsVisible;
      }));

  EXPECT_EQ(base_view_controller_.view.subviews.count, 0u);
  EXPECT_EQ(base_view_controller_.childViewControllers.count, 0u);
}

// Tests that the show/hide animation completions and the user education
// settings callback don't access the Browser when the coordinator was stopped
// and the Browser destroyed before they ran.
// Regression test for crbug.com/596922586.
TEST_F(InactiveTabsCoordinatorTest, StopAndDestroyBrowserDuringAnimations) {
  // Lets the show completion reach `-startUserEducationIfNeeded`, which reads
  // `self.browser`, if it isn't guarded.
  NSUserDefaults* defaults = [NSUserDefaults standardUserDefaults];
  [defaults setBool:NO forKey:kInactiveTabsUserEducationShownOnceKey];

  // Keeps the coordinator alive past `-stop`, as pending UIKit animation
  // completions may do in production.
  InactiveTabsCoordinator* coordinator = coordinator_;
  coordinator_ = nil;

  [coordinator show];
  [coordinator hide];

  [coordinator stop];
  browser_.reset();

  // Nothing observable changes once the animation completions ran, so wait for
  // longer than the 0.5s animation duration.
  base::test::ios::SpinRunLoopWithMinDelay(base::Seconds(1));
  [coordinator presentSettings];

  // The user education screen was never started.
  EXPECT_FALSE([defaults boolForKey:kInactiveTabsUserEducationShownOnceKey]);
  EXPECT_EQ(base_view_controller_.view.subviews.count, 0u);
  EXPECT_EQ(base_view_controller_.childViewControllers.count, 0u);
}
