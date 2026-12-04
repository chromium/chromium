// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/autofill/authentication/coordinator/card_unmask_authentication_coordinator.h"

#import <UIKit/UIKit.h>

#import <memory>
#import <vector>

#import "base/functional/bind.h"
#import "base/functional/callback_helpers.h"
#import "base/memory/raw_ptr.h"
#import "base/test/ios/wait_util.h"
#import "components/autofill/core/browser/payments/card_unmask_challenge_option.h"
#import "components/autofill/core/browser/ui/payments/card_unmask_authentication_selection_dialog_controller_impl.h"
#import "ios/chrome/browser/autofill/model/bottom_sheet/autofill_bottom_sheet_java_script_feature.h"
#import "ios/chrome/browser/autofill/model/bottom_sheet/autofill_bottom_sheet_tab_helper.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_tab_helper.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/autofill_commands.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/test/scoped_key_window.h"
#import "ios/web/public/test/fakes/fake_web_frames_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"

namespace {

using base::test::ios::kWaitForUIElementTimeout;
using base::test::ios::WaitUntilConditionOrTimeout;

class CardUnmaskAuthenticationCoordinatorTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    profile_ = TestProfileIOS::Builder().Build();
    browser_ = std::make_unique<TestBrowser>(profile_.get());

    auto web_state = std::make_unique<web::FakeWebState>();
    web_state->SetBrowserState(profile_.get());
    web_state->SetWebFramesManager(
        AutofillBottomSheetJavaScriptFeature::GetInstance()
            ->GetSupportedContentWorld(),
        std::make_unique<web::FakeWebFramesManager>());
    web_state_ = web_state.get();
    browser_->GetWebStateList()->InsertWebState(
        std::move(web_state),
        WebStateList::InsertionParams::Automatic().Activate());
    ActorTabHelper::CreateForWebState(web_state_);
    AutofillBottomSheetTabHelper::CreateForWebState(web_state_);

    mock_autofill_commands_ = OCMProtocolMock(@protocol(AutofillCommands));
    [browser_->GetCommandDispatcher()
        startDispatchingToTarget:mock_autofill_commands_
                     forProtocol:@protocol(AutofillCommands)];

    base_view_controller_ = [[UIViewController alloc] init];
    scoped_key_window_.Get().rootViewController = base_view_controller_;
  }

  void TearDown() override {
    web_state_ = nullptr;
    browser_.reset();
    profile_.reset();
    PlatformTest::TearDown();
  }

  // Installs a selection dialog controller on the active WebState and creates a
  // `CardUnmaskAuthenticationCoordinator` configured for selection mode.
  CardUnmaskAuthenticationCoordinator* CreateSelectionCoordinator(
      base::OnceClosure cancel_callback) {
    std::vector<autofill::CardUnmaskChallengeOption> challenge_options = {
        autofill::CardUnmaskChallengeOption(
            autofill::CardUnmaskChallengeOption::ChallengeOptionId("id1"),
            autofill::CardUnmaskChallengeOptionType::kSmsOtp, u"challenge_info",
            /*challenge_length_input=*/6U),
    };
    auto controller = std::make_unique<
        autofill::CardUnmaskAuthenticationSelectionDialogControllerImpl>(
        challenge_options, base::DoNothing(), std::move(cancel_callback));
    AutofillBottomSheetTabHelper::FromWebState(web_state_)
        ->ShowCardUnmaskAuthenticationSelection(std::move(controller));

    CardUnmaskAuthenticationCoordinator* coordinator =
        [[CardUnmaskAuthenticationCoordinator alloc]
            initWithBaseViewController:base_view_controller_
                               browser:browser_.get()];
    coordinator.shouldStartWithCvcAuth = NO;
    return coordinator;
  }

  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<TestBrowser> browser_;
  raw_ptr<web::FakeWebState> web_state_ = nullptr;
  id mock_autofill_commands_;
  ScopedKeyWindow scoped_key_window_;
  UIViewController* base_view_controller_;
};

// Tests that `-start` defers presenting the navigation controller until an
// in-flight modal presentation and its queued dismissal finish.
TEST_F(CardUnmaskAuthenticationCoordinatorTest,
       DefersPresentationUntilTransitionCompletes) {
  UIViewController* prior_modal = [[UIViewController alloc] init];
  [base_view_controller_ presentViewController:prior_modal
                                      animated:YES
                                    completion:nil];
  ASSERT_TRUE(prior_modal.isBeingPresented);

  ExecuteWhenTransitionsComplete(
      ^{
        [prior_modal dismissViewControllerAnimated:YES completion:nil];
      },
      base_view_controller_);

  CardUnmaskAuthenticationCoordinator* coordinator =
      CreateSelectionCoordinator(base::DoNothing());
  [coordinator start];

  EXPECT_TRUE(WaitUntilConditionOrTimeout(
      kWaitForUIElementTimeout, /*run_message_loop=*/true, ^{
        return [base_view_controller_.presentedViewController
            isKindOfClass:[UINavigationController class]];
      }));

  [coordinator stop];
  coordinator = nil;
  EXPECT_TRUE(WaitUntilConditionOrTimeout(
      kWaitForUIElementTimeout, /*run_message_loop=*/true, ^{
        return base_view_controller_.presentedViewController == nil;
      }));
}

// Tests that calling `-stop` before the deferred presentation runs still closes
// the selection dialog controller (invoking its cancel callback) and prevents
// presenting the navigation controller once transitions complete.
TEST_F(CardUnmaskAuthenticationCoordinatorTest,
       StopBeforeDeferredPresentationCancelsUnmasking) {
  UIViewController* prior_modal = [[UIViewController alloc] init];
  [base_view_controller_ presentViewController:prior_modal
                                      animated:YES
                                    completion:nil];
  ASSERT_TRUE(prior_modal.isBeingPresented);

  __block BOOL cancel_callback_called = NO;
  CardUnmaskAuthenticationCoordinator* coordinator =
      CreateSelectionCoordinator(base::BindOnce(^{
        cancel_callback_called = YES;
      }));
  [coordinator start];
  [coordinator stop];
  coordinator = nil;

  // Stopping synchronously destroys the selection mediator and closes the
  // controller, even though the navigation controller was never presented.
  EXPECT_TRUE(cancel_callback_called);

  ExecuteWhenTransitionsComplete(
      ^{
        [prior_modal dismissViewControllerAnimated:NO completion:nil];
      },
      base_view_controller_);

  EXPECT_TRUE(WaitUntilConditionOrTimeout(
      kWaitForUIElementTimeout, /*run_message_loop=*/true, ^{
        return base_view_controller_.presentedViewController == nil;
      }));
}

}  // namespace
