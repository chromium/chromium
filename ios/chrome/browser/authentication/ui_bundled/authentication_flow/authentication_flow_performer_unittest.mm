// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/authentication/ui_bundled/authentication_flow/authentication_flow_performer.h"

#import <UIKit/UIKit.h>

#import <memory>

#import "base/test/metrics/user_action_tester.h"
#import "ios/chrome/browser/authentication/ui_bundled/authentication_flow/authentication_flow_performer_delegate.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_manager_ios.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/chrome/test/scoped_key_window.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

namespace {

class AuthenticationFlowPerformerTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    profile_ =
        profile_manager_.AddProfileWithBuilder(TestProfileIOS::Builder());
    browser_ = std::make_unique<TestBrowser>(profile_.get());
    view_controller_ = [[UIViewController alloc] init];
    [scoped_key_window_.Get() setRootViewController:view_controller_];
    delegate_mock_ =
        OCMStrictProtocolMock(@protocol(AuthenticationFlowPerformerDelegate));
    performer_ =
        [[AuthenticationFlowPerformer alloc] initWithDelegate:delegate_mock_
                                         changeProfileHandler:nil];
  }

  void TearDown() override {
    [performer_ interrupt];
    performer_ = nil;
    browser_.reset();
    profile_ = nullptr;
    EXPECT_OCMOCK_VERIFY(delegate_mock_);
    PlatformTest::TearDown();
  }

  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  TestProfileManagerIOS profile_manager_;
  raw_ptr<TestProfileIOS> profile_;
  std::unique_ptr<Browser> browser_;
  ScopedKeyWindow scoped_key_window_;
  UIViewController* view_controller_ = nil;
  id<AuthenticationFlowPerformerDelegate> delegate_mock_ = nil;
  AuthenticationFlowPerformer* performer_ = nil;
};

// Tests that interrupting the performer dismisses a presented authentication
// error alert without invoking the OK completion callback.
TEST_F(AuthenticationFlowPerformerTest, TestInterruptDismissesErrorAlert) {
  base::UserActionTester user_actions;
  NSError* error = [NSError errorWithDomain:@"foo" code:0 userInfo:nil];
  __block BOOL completion_called = NO;

  [performer_ showAuthenticationError:error
                       withCompletion:^{
                         completion_called = YES;
                       }
                       viewController:view_controller_
                              browser:browser_.get()];

  ASSERT_TRUE([view_controller_.presentedViewController
      isKindOfClass:[UIAlertController class]]);
  EXPECT_EQ(1, user_actions.GetActionCount(
                   "Signin_AuthenticationFlowPerformer_ErrorDialog_Presented"));

  id view_controller_mock = OCMPartialMock(view_controller_);
  OCMExpect([[view_controller_mock andForwardToRealObject]
      dismissViewControllerAnimated:NO
                         completion:nil]);

  [performer_ interrupt];

  EXPECT_OCMOCK_VERIFY(view_controller_mock);
  EXPECT_FALSE(completion_called);
  EXPECT_EQ(0, user_actions.GetActionCount(
                   "Signin_AuthenticationFlowPerformer_ErrorDialog_Confirmed"));
}

}  // namespace
