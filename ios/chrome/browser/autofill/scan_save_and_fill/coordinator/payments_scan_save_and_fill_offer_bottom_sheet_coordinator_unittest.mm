// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/autofill/scan_save_and_fill/coordinator/payments_scan_save_and_fill_offer_bottom_sheet_coordinator.h"

#import <string>
#import <utility>

#import "base/test/ios/wait_util.h"
#import "base/test/metrics/histogram_tester.h"
#import "components/autofill/core/browser/form_import/form_data_importer.h"
#import "components/autofill/core/browser/form_import/payments/payments_form_data_importer.h"
#import "components/autofill/ios/browser/form_suggestion.h"
#import "components/autofill/ios/browser/test_autofill_client_ios.h"
#import "components/autofill/ios/form_util/form_activity_params.h"
#import "ios/chrome/browser/autofill/model/bottom_sheet/autofill_bottom_sheet_java_script_feature.h"
#import "ios/chrome/browser/autofill/model/form_input_suggestions_provider.h"
#import "ios/chrome/browser/autofill/model/form_suggestion_tab_helper.h"
#import "ios/chrome/browser/autofill/scan_save_and_fill/coordinator/payments_scan_save_and_fill_offer_bottom_sheet_mediator.h"
#import "ios/chrome/browser/autofill/scan_save_and_fill/ui/payments_scan_save_and_fill_offer_bottom_sheet_delegate.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/autofill_commands.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/tabs/model/tab_helper_util.h"
#import "ios/chrome/test/scoped_key_window.h"
#import "ios/web/public/test/fakes/fake_web_frame.h"
#import "ios/web/public/test/fakes/fake_web_frames_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "ios/web/public/web_state.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

@interface PaymentsScanSaveAndFillOfferBottomSheetCoordinator (Testing) <
    PaymentsScanSaveAndFillOfferBottomSheetDelegate>
@end

class PaymentsScanSaveAndFillOfferBottomSheetCoordinatorTest
    : public PlatformTest {
 public:
  void SetUp() override {
    PlatformTest::SetUp();
    profile_ = TestProfileIOS::Builder().Build();
    browser_ = std::make_unique<TestBrowser>(profile_.get());

    auto fake_web_state = std::make_unique<web::FakeWebState>();
    fake_web_state->SetBrowserState(profile_.get());
    auto frames_manager = std::make_unique<web::FakeWebFramesManager>();
    frames_manager->AddWebFrame(web::FakeWebFrame::CreateMainWebFrame());
    fake_web_state->SetWebFramesManager(
        AutofillBottomSheetJavaScriptFeature::GetInstance()
            ->GetSupportedContentWorld(),
        std::move(frames_manager));
    FormSuggestionTabHelper::CreateForWebState(fake_web_state.get(), @[]);
    int web_state_index =
        browser_->GetWebStateList()->InsertWebState(std::move(fake_web_state));
    browser_->GetWebStateList()->ActivateWebStateAt(web_state_index);

    autofill_client_ = std::make_unique<autofill::TestAutofillClientIOS>(
        browser_->GetWebStateList()->GetActiveWebState(), nil);

    mock_commands_handler_ = OCMStrictProtocolMock(@protocol(AutofillCommands));
    [browser_->GetCommandDispatcher()
        startDispatchingToTarget:mock_commands_handler_
                     forProtocol:@protocol(AutofillCommands)];

    base_view_controller_ = [[UIViewController alloc] init];
    [scoped_key_window_.Get() setRootViewController:base_view_controller_];

    CreateCoordinatorWithFrameId(web::kMainFakeFrameId);
  }

  void TearDown() override {
    [coordinator_ stop];
    if (base_view_controller_.presentedViewController) {
      EXPECT_TRUE(WaitForDismissalToComplete());
    }
    PlatformTest::TearDown();
  }

  // Returns the active `WebState`'s `FakeWebFramesManager` for Autofill.
  web::FakeWebFramesManager* GetWebFramesManager() {
    web::WebState* web_state = browser_->GetWebStateList()->GetActiveWebState();
    return static_cast<web::FakeWebFramesManager*>(
        AutofillBottomSheetJavaScriptFeature::GetInstance()
            ->GetWebFramesManager(web_state));
  }

  // Returns a bound `kSaveAndFillCreditCardEntry` suggestion for testing.
  FormSuggestion* MakeSaveAndFillSuggestion() {
    return [FormSuggestion suggestionWithValue:@"Scan card"
                            displayDescription:nil
                                          icon:nil
                                          type:autofill::SuggestionType::
                                                   kSaveAndFillCreditCardEntry
                                       payload:autofill::Suggestion::Payload()
                                requiresReauth:NO];
  }

  // Creates `coordinator_` targeting `frame_id` with a default suggestion.
  void CreateCoordinatorWithFrameId(std::string frame_id) {
    CreateCoordinatorWithFrameId(std::move(frame_id),
                                 MakeSaveAndFillSuggestion());
  }

  // Creates `coordinator_` targeting `frame_id` with `suggestion`.
  void CreateCoordinatorWithFrameId(std::string frame_id,
                                    FormSuggestion* suggestion) {
    autofill::FormActivityParams params;
    params.frame_id = std::move(frame_id);
    default_suggestion_ = suggestion;
    coordinator_ = [[PaymentsScanSaveAndFillOfferBottomSheetCoordinator alloc]
        initWithBaseViewController:base_view_controller_
                           browser:browser_.get()
                            params:std::move(params)
                        suggestion:suggestion];
  }

  // Creates a partial mock of the active `WebState`'s suggestion provider.
  id CreateSuggestionProviderPartialMock() {
    web::WebState* web_state = browser_->GetWebStateList()->GetActiveWebState();
    return OCMPartialMock(FormSuggestionTabHelper::FromWebState(web_state)
                              ->GetAccessoryViewProvider());
  }

  // Sets an expectation on `provider_mock` that `didSelectSuggestion:` is
  // called with the exact bound `default_suggestion_`.
  void ExpectSaveAndFillSuggestionSelection(id provider_mock) {
    autofill::FormActivityParams dummy_params;
    FormSuggestion* expected_suggestion = default_suggestion_;
    [[[provider_mock expect] ignoringNonObjectArgs]
        didSelectSuggestion:[OCMArg checkWithBlock:^BOOL(
                                        FormSuggestion* suggestion) {
          return suggestion == expected_suggestion;
        }]
                    atIndex:0
                     params:dummy_params
                 completion:nil];
  }

  // Creates a partial mock of the active `WebState`'s suggestion provider that
  // rejects any `didSelectSuggestion:` invocation.
  id CreateRejectingSuggestionProviderMock() {
    id provider_mock = CreateSuggestionProviderPartialMock();
    autofill::FormActivityParams dummy_params;
    [[[provider_mock reject] ignoringNonObjectArgs]
        didSelectSuggestion:[OCMArg any]
                    atIndex:0
                     params:dummy_params
                 completion:[OCMArg any]];
    return provider_mock;
  }

  // Inserts and activates a second `FakeWebState` in `browser_`.
  void ActivateNewWebState() {
    auto second_web_state = std::make_unique<web::FakeWebState>();
    second_web_state->SetBrowserState(profile_.get());
    browser_->GetWebStateList()->InsertWebState(
        std::move(second_web_state),
        WebStateList::InsertionParams::Automatic().Activate());
  }

  // Waits until `base_view_controller_` finishes presenting a view controller.
  bool WaitForPresentationToComplete() {
    return base::test::ios::WaitUntilConditionOrTimeout(
        base::test::ios::kWaitForUIElementTimeout, /*run_message_loop=*/true,
        ^bool {
          UIViewController* presented =
              base_view_controller_.presentedViewController;
          return presented && !presented.beingPresented;
        });
  }

  // Waits until `base_view_controller_` has no presented view controller.
  bool WaitForDismissalToComplete() {
    return base::test::ios::WaitUntilConditionOrTimeout(
        base::test::ios::kWaitForUIElementTimeout, /*run_message_loop=*/true,
        ^bool {
          return base_view_controller_.presentedViewController == nil;
        });
  }

  // Registers `web::kChildFakeFrameId` and creates `coordinator_` targeting it.
  web::FakeWebFramesManager* CreateCoordinatorForChildFrame() {
    web::FakeWebFramesManager* frames_manager = GetWebFramesManager();
    frames_manager->AddWebFrame(web::FakeWebFrame::CreateChildWebFrame());
    CreateCoordinatorWithFrameId(web::kChildFakeFrameId);
    return frames_manager;
  }

  // Returns whether the importer recorded a Save/Fill submission or dismissal.
  bool CardSubmittedThroughSaveAndFill() {
    return autofill_client_->GetFormDataImporter()
        ->GetPaymentsFormDataImporter()
        .fetched_payments_data_context()
        .card_submitted_through_save_and_fill;
  }

  // Expects `dismissScanCardSaveAndFillBottomSheet` once and records invocation
  // in `dismiss_command_invoked_`.
  void ExpectDismissCommand() {
    dismiss_command_invoked_ = false;
    bool* invoked = &dismiss_command_invoked_;
    [[[mock_commands_handler_ expect] andDo:^(NSInvocation* invocation) {
      *invoked = true;
    }] dismissScanCardSaveAndFillBottomSheet];
  }

  // Waits until `dismissScanCardSaveAndFillBottomSheet` is invoked (and, when
  // `wait_for_view_dismissal` is true, until the sheet is also dismissed).
  bool WaitForDismissCommand(bool wait_for_view_dismissal = false) {
    return base::test::ios::WaitUntilConditionOrTimeout(
        base::test::ios::kWaitForUIElementTimeout, /*run_message_loop=*/true,
        ^bool {
          return dismiss_command_invoked_ &&
                 (!wait_for_view_dismissal ||
                  base_view_controller_.presentedViewController == nil);
        });
  }

 protected:
  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<TestBrowser> browser_;
  id mock_commands_handler_;
  UIViewController* base_view_controller_;
  ScopedKeyWindow scoped_key_window_;
  FormSuggestion* default_suggestion_;
  PaymentsScanSaveAndFillOfferBottomSheetCoordinator* coordinator_;
  std::unique_ptr<autofill::TestAutofillClientIOS> autofill_client_;
  bool dismiss_command_invoked_ = false;
};

// Tests that `paymentsBottomSheetDidDisappear` triggers the
// `dismissScanCardSaveAndFillBottomSheet` command.
TEST_F(PaymentsScanSaveAndFillOfferBottomSheetCoordinatorTest,
       PaymentsBottomSheetDidDisappear) {
  [coordinator_ start];

  [[mock_commands_handler_ expect] dismissScanCardSaveAndFillBottomSheet];

  [coordinator_ paymentsBottomSheetDidDisappear];

  EXPECT_OCMOCK_VERIFY(mock_commands_handler_);
}

// Tests that `didTapScanCardButton` triggers the
// `dismissScanCardSaveAndFillBottomSheet` command, forwards the bound
// suggestion to the provider, and sets the acceptance flag.
TEST_F(PaymentsScanSaveAndFillOfferBottomSheetCoordinatorTest,
       DidTapScanCardButton) {
  id provider_mock = CreateSuggestionProviderPartialMock();
  ExpectSaveAndFillSuggestionSelection(provider_mock);

  [coordinator_ start];
  ExpectDismissCommand();

  EXPECT_FALSE(CardSubmittedThroughSaveAndFill());

  [coordinator_ didTapScanCardButton];

  EXPECT_TRUE(WaitForDismissCommand());
  EXPECT_OCMOCK_VERIFY(provider_mock);
  EXPECT_OCMOCK_VERIFY(mock_commands_handler_);
  EXPECT_TRUE(CardSubmittedThroughSaveAndFill());
  [provider_mock stopMocking];
}

// Tests that `didTapOnCancelButton` triggers the
// `dismissScanCardSaveAndFillBottomSheet` command and sets the cancellation
// flag.
TEST_F(PaymentsScanSaveAndFillOfferBottomSheetCoordinatorTest,
       DidTapOnCancelButton) {
  [coordinator_ start];
  ExpectDismissCommand();

  EXPECT_FALSE(CardSubmittedThroughSaveAndFill());

  [coordinator_ didTapOnCancelButton];

  EXPECT_TRUE(WaitForDismissCommand());
  EXPECT_OCMOCK_VERIFY(mock_commands_handler_);
  EXPECT_TRUE(CardSubmittedThroughSaveAndFill());
}

// Tests that removing the triggering subframe dismisses the bottom sheet via
// `dismissScanCardSaveAndFillBottomSheet` and ignores subsequent disappear
// callbacks.
TEST_F(PaymentsScanSaveAndFillOfferBottomSheetCoordinatorTest,
       DismissesWhenTriggeringFrameBecomesUnavailable) {
  web::FakeWebFramesManager* frames_manager = CreateCoordinatorForChildFrame();
  [coordinator_ start];
  ASSERT_NE(nil, base_view_controller_.presentedViewController);

  [[mock_commands_handler_ expect] dismissScanCardSaveAndFillBottomSheet];
  frames_manager->RemoveWebFrame(web::kChildFakeFrameId);

  // Subsequent disappear events must not trigger a second dismissal command.
  [coordinator_ paymentsBottomSheetDidDisappear];

  EXPECT_OCMOCK_VERIFY(mock_commands_handler_);
}

// Tests that starting the coordinator aborts presentation when the triggering
// frame is already unavailable.
TEST_F(PaymentsScanSaveAndFillOfferBottomSheetCoordinatorTest,
       DoesNotPresentWhenTriggeringFrameAlreadyUnavailable) {
  CreateCoordinatorWithFrameId(web::kChildFakeFrameId);

  [[mock_commands_handler_ expect] dismissScanCardSaveAndFillBottomSheet];
  [coordinator_ start];

  EXPECT_EQ(nil, base_view_controller_.presentedViewController);
  EXPECT_OCMOCK_VERIFY(mock_commands_handler_);
}

// Tests that `-stop` dismisses the presented view controller cleanly.
TEST_F(PaymentsScanSaveAndFillOfferBottomSheetCoordinatorTest,
       StopDismissesPresentedViewController) {
  [coordinator_ start];
  ASSERT_TRUE(WaitForPresentationToComplete());

  [coordinator_ stop];

  EXPECT_TRUE(WaitForDismissalToComplete());
  EXPECT_OCMOCK_VERIFY(mock_commands_handler_);
}

// Tests that if the originating subframe becomes unavailable while the accept
// dismissal animation is in flight, suggestion selection is suppressed and
// dismissal cleanup runs exactly once.
TEST_F(PaymentsScanSaveAndFillOfferBottomSheetCoordinatorTest,
       DoesNotSelectSuggestionWhenFrameUnavailableDuringAcceptDismissal) {
  id provider_mock = CreateRejectingSuggestionProviderMock();

  web::FakeWebFramesManager* frames_manager = CreateCoordinatorForChildFrame();
  [coordinator_ start];
  ASSERT_TRUE(WaitForPresentationToComplete());

  ExpectDismissCommand();

  [coordinator_ didTapScanCardButton];
  // Remove the originating frame while the dismissal animation is in flight.
  frames_manager->RemoveWebFrame(web::kChildFakeFrameId);

  EXPECT_TRUE(WaitForDismissCommand());
  EXPECT_FALSE(CardSubmittedThroughSaveAndFill());
  EXPECT_OCMOCK_VERIFY(provider_mock);
  EXPECT_OCMOCK_VERIFY(mock_commands_handler_);
  [provider_mock stopMocking];
}

// Tests that stopping and releasing the coordinator while the bottom sheet
// presentation is still in flight still dismisses the view controller once
// presentation finishes, rather than leaving an orphaned sheet on screen.
TEST_F(PaymentsScanSaveAndFillOfferBottomSheetCoordinatorTest,
       DismissesSheetWhenStoppedDuringPresentation) {
  [coordinator_ start];
  ASSERT_NE(nil, base_view_controller_.presentedViewController);
  ASSERT_TRUE(base_view_controller_.presentedViewController.beingPresented);

  [coordinator_ stop];
  coordinator_ = nil;

  EXPECT_TRUE(WaitForDismissalToComplete());
}

// Tests that tapping cancel while presentation is still in flight defers
// dismissal until presentation completes and still dismisses the sheet and
// cleans up the coordinator.
TEST_F(PaymentsScanSaveAndFillOfferBottomSheetCoordinatorTest,
       MidPresentationCancelStillDismissesSheetAndCleansUp) {
  [coordinator_ start];
  ASSERT_NE(nil, base_view_controller_.presentedViewController);
  ASSERT_TRUE(base_view_controller_.presentedViewController.beingPresented);

  ExpectDismissCommand();

  [coordinator_ didTapOnCancelButton];

  EXPECT_TRUE(WaitForDismissCommand(/*wait_for_view_dismissal=*/true));
  EXPECT_OCMOCK_VERIFY(mock_commands_handler_);
}

// Tests that tapping the scan card button while presentation is still in
// flight, followed by originating frame removal before presentation completes,
// still dismisses the sheet cleanly without dispatching a suggestion.
TEST_F(PaymentsScanSaveAndFillOfferBottomSheetCoordinatorTest,
       MidPresentationAcceptThenFrameRemovalDismissesWithoutSuggestion) {
  id provider_mock = CreateRejectingSuggestionProviderMock();

  web::FakeWebFramesManager* frames_manager = CreateCoordinatorForChildFrame();
  [coordinator_ start];
  ASSERT_NE(nil, base_view_controller_.presentedViewController);
  ASSERT_TRUE(base_view_controller_.presentedViewController.beingPresented);

  ExpectDismissCommand();

  [coordinator_ didTapScanCardButton];
  frames_manager->RemoveWebFrame(web::kChildFakeFrameId);

  EXPECT_TRUE(WaitForDismissCommand(/*wait_for_view_dismissal=*/true));
  EXPECT_FALSE(CardSubmittedThroughSaveAndFill());
  EXPECT_OCMOCK_VERIFY(provider_mock);
  EXPECT_OCMOCK_VERIFY(mock_commands_handler_);
  [provider_mock stopMocking];
}

// Tests that starting the coordinator fails closed when `params.frame_id` is
// empty.
TEST_F(PaymentsScanSaveAndFillOfferBottomSheetCoordinatorTest,
       DoesNotPresentWhenFrameIdEmpty) {
  CreateCoordinatorWithFrameId("");

  [[mock_commands_handler_ expect] dismissScanCardSaveAndFillBottomSheet];
  [coordinator_ start];

  EXPECT_EQ(nil, base_view_controller_.presentedViewController);
  EXPECT_OCMOCK_VERIFY(mock_commands_handler_);
}

// Tests that starting the coordinator fails closed when `suggestion` is nil.
TEST_F(PaymentsScanSaveAndFillOfferBottomSheetCoordinatorTest,
       DoesNotPresentWhenSuggestionNil) {
  CreateCoordinatorWithFrameId(web::kMainFakeFrameId, /*suggestion=*/nil);

  [[mock_commands_handler_ expect] dismissScanCardSaveAndFillBottomSheet];
  [coordinator_ start];

  EXPECT_EQ(nil, base_view_controller_.presentedViewController);
  EXPECT_OCMOCK_VERIFY(mock_commands_handler_);
}

// Tests that starting the coordinator fails closed when there is no active
// `WebState`.
TEST_F(PaymentsScanSaveAndFillOfferBottomSheetCoordinatorTest,
       DoesNotPresentWhenActiveWebStateNull) {
  autofill_client_.reset();
  CloseAllWebStates(*browser_->GetWebStateList(),
                    WebStateList::ClosingReason::kDefault);
  ASSERT_EQ(nullptr, browser_->GetWebStateList()->GetActiveWebState());

  [[mock_commands_handler_ expect] dismissScanCardSaveAndFillBottomSheet];
  [coordinator_ start];

  EXPECT_EQ(nil, base_view_controller_.presentedViewController);
  EXPECT_OCMOCK_VERIFY(mock_commands_handler_);
}

// Tests that switching the active `WebState` while the bottom sheet is shown
// dismisses the sheet and ignores subsequent disappear callbacks.
TEST_F(PaymentsScanSaveAndFillOfferBottomSheetCoordinatorTest,
       DismissesWhenActiveWebStateChanges) {
  [coordinator_ start];
  ASSERT_NE(nil, base_view_controller_.presentedViewController);

  [[mock_commands_handler_ expect] dismissScanCardSaveAndFillBottomSheet];
  ActivateNewWebState();

  // Subsequent disappear events must not trigger a second dismissal command.
  [coordinator_ paymentsBottomSheetDidDisappear];

  EXPECT_OCMOCK_VERIFY(mock_commands_handler_);
}

// Tests that switching the active `WebState` while the accept dismissal
// animation is in flight suppresses suggestion selection and still cleans up
// the coordinator once dismissal completes.
TEST_F(PaymentsScanSaveAndFillOfferBottomSheetCoordinatorTest,
       DoesNotSelectSuggestionWhenActiveWebStateChangesDuringAcceptDismissal) {
  id provider_mock = CreateRejectingSuggestionProviderMock();

  [coordinator_ start];
  ASSERT_TRUE(WaitForPresentationToComplete());

  ExpectDismissCommand();

  [coordinator_ didTapScanCardButton];
  ActivateNewWebState();

  EXPECT_TRUE(WaitForDismissCommand());
  EXPECT_FALSE(CardSubmittedThroughSaveAndFill());
  EXPECT_OCMOCK_VERIFY(provider_mock);
  EXPECT_OCMOCK_VERIFY(mock_commands_handler_);
  [provider_mock stopMocking];
}

// Tests that calling `-stop` while the accept dismissal animation is in flight
// suppresses suggestion selection and avoids invoking the dismissal command.
TEST_F(PaymentsScanSaveAndFillOfferBottomSheetCoordinatorTest,
       StopDuringAcceptDismissalSuppressesSuggestionSelection) {
  id provider_mock = CreateRejectingSuggestionProviderMock();

  [coordinator_ start];
  ASSERT_TRUE(WaitForPresentationToComplete());

  [coordinator_ didTapScanCardButton];
  [coordinator_ stop];

  EXPECT_TRUE(WaitForDismissalToComplete());
  EXPECT_FALSE(CardSubmittedThroughSaveAndFill());
  EXPECT_OCMOCK_VERIFY(provider_mock);
  EXPECT_OCMOCK_VERIFY(mock_commands_handler_);
  [provider_mock stopMocking];
}

// Tests that re-entrant button taps and disappear callbacks after accepting
// are ignored so suggestion selection, metrics, and dismissal run once.
TEST_F(PaymentsScanSaveAndFillOfferBottomSheetCoordinatorTest,
       IgnoresReentrantButtonTaps) {
  base::HistogramTester histogram_tester;
  id provider_mock = CreateSuggestionProviderPartialMock();
  ExpectSaveAndFillSuggestionSelection(provider_mock);

  [coordinator_ start];
  ASSERT_TRUE(WaitForPresentationToComplete());

  ExpectDismissCommand();

  [coordinator_ didTapScanCardButton];
  [coordinator_ didTapScanCardButton];
  [coordinator_ didTapOnCancelButton];
  [coordinator_ paymentsBottomSheetDidDisappear];

  EXPECT_TRUE(WaitForDismissCommand());
  histogram_tester.ExpectUniqueSample(
      "IOS.ScanCardBottomSheet.ExitReason",
      static_cast<int>(
          ScanCardSuggestionBottomSheetExitReason::kAcceptSuggestion),
      1);
  EXPECT_OCMOCK_VERIFY(provider_mock);
  EXPECT_OCMOCK_VERIFY(mock_commands_handler_);
  [provider_mock stopMocking];
}

// Tests that `paymentsBottomSheetDidDisappear` does not tear down the sheet
// when it disappears only because a modal was presented on top of it.
TEST_F(PaymentsScanSaveAndFillOfferBottomSheetCoordinatorTest,
       IgnoresDisappearWhenPresentingCoveringModal) {
  [coordinator_ start];
  ASSERT_TRUE(WaitForPresentationToComplete());

  UIViewController* covering_vc = [[UIViewController alloc] init];
  covering_vc.modalPresentationStyle = UIModalPresentationFullScreen;
  [base_view_controller_.presentedViewController
      presentViewController:covering_vc
                   animated:NO
                 completion:nil];
  ASSERT_NE(
      nil,
      base_view_controller_.presentedViewController.presentedViewController);

  [coordinator_ paymentsBottomSheetDidDisappear];

  EXPECT_OCMOCK_VERIFY(mock_commands_handler_);
}
