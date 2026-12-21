// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/passwords/password_suggestion/coordinator/password_suggestion_coordinator.h"

#import <UIKit/UIKit.h>

#import <memory>
#import <optional>

#import "base/memory/weak_ptr.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/web/public/js_messaging/web_frame.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

// Exposes private methods driven by UIKit callbacks so tests can run them
// without a real sheet presentation.
@interface PasswordSuggestionCoordinator (Testing)
- (void)dismissWithRefocus:(BOOL)refocus;
- (void)finishDismissalWithRefocus:(BOOL)refocus;
- (void)confirmationAlertPrimaryAction;
- (void)applicationDidEnterBackground:(NSNotification*)notification;
@end

namespace {

NSString* const kPasswordSuggestion = @"strong_password";

class PasswordSuggestionCoordinatorTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    profile_ = TestProfileIOS::Builder().Build();
    browser_.emplace(profile_.get());
    base_view_controller_ = [[UIViewController alloc] init];
    coordinator_ = [[PasswordSuggestionCoordinator alloc]
        initWithBaseViewController:base_view_controller_
                           browser:&browser_.value()
                passwordSuggestion:kPasswordSuggestion
                             frame:base::WeakPtr<web::WebFrame>()
                   decisionHandler:^(BOOL accept) {
                     decision_calls_++;
                   }
                         proactive:YES];
  }

  void TearDown() override {
    [coordinator_ stop];
    coordinator_ = nil;
    browser_.reset();
    profile_.reset();
    PlatformTest::TearDown();
  }

  // Stops `coordinator_` and destroys the Browser, mirroring scene teardown
  // while the sheet dismissal animation is still in flight.
  void StopCoordinatorAndDestroyBrowser() {
    [coordinator_ stop];
    browser_.reset();
  }

  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::optional<TestBrowser> browser_;
  UIViewController* base_view_controller_;
  PasswordSuggestionCoordinator* coordinator_;
  int decision_calls_ = 0;
};

// Tests that finishing the dismissal after `-stop` and Browser destruction
// doesn't crash.
TEST_F(PasswordSuggestionCoordinatorTest,
       FinishDismissalAfterStopAndBrowserDestructionIsNoOp) {
  StopCoordinatorAndDestroyBrowser();

  [coordinator_ finishDismissalWithRefocus:YES];
  [coordinator_ finishDismissalWithRefocus:NO];
}

// Tests that dismissing after `-stop` and Browser destruction neither crashes
// nor invokes the decision handler.
TEST_F(PasswordSuggestionCoordinatorTest,
       DismissAfterStopAndBrowserDestructionIsNoOp) {
  StopCoordinatorAndDestroyBrowser();

  [coordinator_ dismissWithRefocus:NO];

  EXPECT_EQ(decision_calls_, 0);
}

// Tests that a late accept tap after `-stop` and Browser destruction neither
// crashes nor invokes the decision handler.
TEST_F(PasswordSuggestionCoordinatorTest,
       PrimaryActionAfterStopAndBrowserDestructionIsNoOp) {
  StopCoordinatorAndDestroyBrowser();

  [coordinator_ confirmationAlertPrimaryAction];

  EXPECT_EQ(decision_calls_, 0);
}

// Tests that a background notification after `-stop` and Browser destruction
// neither crashes nor invokes the decision handler.
TEST_F(PasswordSuggestionCoordinatorTest,
       BackgroundNotificationAfterStopAndBrowserDestructionIsNoOp) {
  StopCoordinatorAndDestroyBrowser();

  [coordinator_
      applicationDidEnterBackground:
          [NSNotification
              notificationWithName:UIApplicationDidEnterBackgroundNotification
                            object:nil]];

  EXPECT_EQ(decision_calls_, 0);
}

}  // namespace
