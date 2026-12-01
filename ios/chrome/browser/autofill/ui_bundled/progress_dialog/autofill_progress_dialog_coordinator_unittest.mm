// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/autofill/ui_bundled/progress_dialog/autofill_progress_dialog_coordinator.h"

#import <UIKit/UIKit.h>

#import "base/functional/bind.h"
#import "base/functional/callback_helpers.h"
#import "base/test/ios/wait_util.h"
#import "components/autofill/core/browser/ui/payments/autofill_progress_ui_type.h"
#import "components/autofill/ios/browser/autofill_agent.h"
#import "components/autofill/ios/browser/autofill_java_script_feature.h"
#import "components/autofill/ios/browser/test_autofill_client_ios.h"
#import "ios/chrome/browser/autofill/ui_bundled/chrome_autofill_client_ios.h"
#import "ios/chrome/browser/autofill/ui_bundled/ios_chrome_payments_autofill_client.h"
#import "ios/chrome/browser/infobars/model/infobar_manager_impl.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/autofill_commands.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/chrome/test/scoped_key_window.h"
#import "ios/web/public/test/fakes/fake_web_frames_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

namespace {

using base::test::ios::kWaitForUIElementTimeout;
using base::test::ios::WaitUntilConditionOrTimeout;

class AutofillProgressDialogCoordinatorTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    profile_ = TestProfileIOS::Builder().Build();
    browser_ = std::make_unique<TestBrowser>(profile_.get());

    auto web_state = std::make_unique<web::FakeWebState>();
    web_state->SetBrowserState(profile_.get());
    web_state->SetWebFramesManager(
        autofill::AutofillJavaScriptFeature::GetInstance()
            ->GetSupportedContentWorld(),
        std::make_unique<web::FakeWebFramesManager>());
    web::WebState* raw_web_state = web_state.get();
    browser_->GetWebStateList()->InsertWebState(
        std::move(web_state),
        WebStateList::InsertionParams::Automatic().Activate());

    InfoBarManagerImpl::CreateForWebState(raw_web_state);
    autofill_agent_ =
        [[AutofillAgent alloc] initWithPrefService:profile_->GetPrefs()
                                          webState:raw_web_state];
    autofill_client_ = std::make_unique<
        autofill::WithFakedFromWebState<autofill::ChromeAutofillClientIOS>>(
        profile_.get(), raw_web_state,
        InfoBarManagerImpl::FromWebState(raw_web_state), autofill_agent_);

    mock_autofill_commands_ = OCMProtocolMock(@protocol(AutofillCommands));
    autofill_client_->set_commands_handler(mock_autofill_commands_);
    [browser_->GetCommandDispatcher()
        startDispatchingToTarget:mock_autofill_commands_
                     forProtocol:@protocol(AutofillCommands)];

    base_view_controller_ = [[UIViewController alloc] init];
    scoped_key_window_.Get().rootViewController = base_view_controller_;
  }

  void TearDown() override {
    autofill_client_.reset();
    autofill_agent_ = nil;
    browser_.reset();
    profile_.reset();
    PlatformTest::TearDown();
  }

  // Creates a new `AutofillProgressDialogCoordinator` backed by a freshly
  // initialized progress dialog model on `base_view_controller`.
  AutofillProgressDialogCoordinator* CreateCoordinator(
      UIViewController* base_view_controller) {
    autofill_client_->GetPaymentsAutofillClient()->ShowAutofillProgressDialog(
        autofill::AutofillProgressUiType::kVirtualCardUnmaskProgressUi,
        base::DoNothing());
    return [[AutofillProgressDialogCoordinator alloc]
        initWithBaseViewController:base_view_controller
                           browser:browser_.get()];
  }

  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<TestBrowser> browser_;
  AutofillAgent* autofill_agent_;
  std::unique_ptr<
      autofill::WithFakedFromWebState<autofill::ChromeAutofillClientIOS>>
      autofill_client_;
  id mock_autofill_commands_;
  ScopedKeyWindow scoped_key_window_;
  UIViewController* base_view_controller_;
};

// Tests that calling `-stop` mid-presentation defers dismissal until
// presentation completes and allows a follow-up modal queued via
// `ExecuteWhenTransitionsComplete()` to present even if the coordinator is
// deallocated immediately.
TEST_F(AutofillProgressDialogCoordinatorTest,
       StopMidPresentationAllowsFollowUpPresentation) {
  AutofillProgressDialogCoordinator* coordinator =
      CreateCoordinator(base_view_controller_);
  [coordinator start];
  ASSERT_NE(nil, base_view_controller_.presentedViewController);
  ASSERT_TRUE(base_view_controller_.presentedViewController.isBeingPresented);

  [coordinator stop];
  // Release the coordinator immediately, matching `BrowserModalHost` teardown.
  coordinator = nil;

  UIViewController* follow_up_vc = [[UIViewController alloc] init];
  ExecuteWhenTransitionsComplete(
      ^{
        [base_view_controller_ presentViewController:follow_up_vc
                                            animated:NO
                                          completion:nil];
      },
      base_view_controller_);

  EXPECT_TRUE(WaitUntilConditionOrTimeout(
      kWaitForUIElementTimeout, /*run_message_loop=*/true, ^{
        return base_view_controller_.presentedViewController == follow_up_vc;
      }));
}

// Tests that calling `-stop` after presentation completes dismisses the dialog.
TEST_F(AutofillProgressDialogCoordinatorTest,
       StopAfterPresentationDismissesDialog) {
  AutofillProgressDialogCoordinator* coordinator =
      CreateCoordinator(base_view_controller_);
  [coordinator start];
  ASSERT_TRUE(WaitUntilConditionOrTimeout(
      kWaitForUIElementTimeout, /*run_message_loop=*/true, ^{
        UIViewController* presented =
            base_view_controller_.presentedViewController;
        return presented != nil && !presented.isBeingPresented;
      }));

  [coordinator stop];
  coordinator = nil;

  EXPECT_TRUE(WaitUntilConditionOrTimeout(
      kWaitForUIElementTimeout, /*run_message_loop=*/true, ^{
        return base_view_controller_.presentedViewController == nil;
      }));
}

// Tests that calling `-stop` while presentation is deferred behind an existing
// transition prevents the dialog from presenting once that transition ends.
TEST_F(AutofillProgressDialogCoordinatorTest,
       StopBeforeDeferredPresentationDoesNotPresent) {
  UIViewController* existing_vc = [[UIViewController alloc] init];
  [base_view_controller_ presentViewController:existing_vc
                                      animated:YES
                                    completion:nil];
  ASSERT_TRUE(existing_vc.isBeingPresented);

  AutofillProgressDialogCoordinator* coordinator =
      CreateCoordinator(base_view_controller_);
  [coordinator start];
  [coordinator stop];
  coordinator = nil;

  // Dismiss the existing modal once its presentation finishes.
  ExecuteWhenTransitionsComplete(
      ^{
        [existing_vc dismissViewControllerAnimated:NO completion:nil];
      },
      base_view_controller_);

  EXPECT_TRUE(WaitUntilConditionOrTimeout(
      kWaitForUIElementTimeout, /*run_message_loop=*/true, ^{
        return base_view_controller_.presentedViewController == nil;
      }));
}

}  // namespace
