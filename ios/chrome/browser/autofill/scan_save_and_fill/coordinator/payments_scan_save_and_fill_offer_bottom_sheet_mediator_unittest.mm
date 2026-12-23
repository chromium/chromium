// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/autofill/scan_save_and_fill/coordinator/payments_scan_save_and_fill_offer_bottom_sheet_mediator.h"

#import <memory>
#import <optional>

#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_mock_clock_override.h"
#import "base/time/time.h"
#import "components/autofill/core/browser/form_import/form_data_importer.h"
#import "components/autofill/core/browser/form_import/payments/payments_form_data_importer.h"
#import "components/autofill/ios/browser/form_suggestion.h"
#import "components/autofill/ios/browser/form_suggestion_provider.h"
#import "components/autofill/ios/browser/test_autofill_client_ios.h"
#import "components/autofill/ios/form_util/form_activity_params.h"
#import "ios/chrome/browser/autofill/model/bottom_sheet/autofill_bottom_sheet_java_script_feature.h"
#import "ios/chrome/browser/autofill/model/form_input_suggestions_provider.h"
#import "ios/chrome/browser/autofill/model/form_suggestion_tab_helper.h"
#import "ios/chrome/browser/autofill/scan_save_and_fill/ui/payments_scan_save_and_fill_offer_bottom_sheet_consumer.h"
#import "ios/chrome/browser/shared/model/web_state_list/test/fake_web_state_list_delegate.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/web/public/test/fakes/fake_navigation_context.h"
#import "ios/web/public/test/fakes/fake_web_frame.h"
#import "ios/web/public/test/fakes/fake_web_frames_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

class PaymentsScanSaveAndFillOfferBottomSheetMediatorTest
    : public PlatformTest {
 public:
  PaymentsScanSaveAndFillOfferBottomSheetMediatorTest()
      : task_environment_(base::test::TaskEnvironment::TimeSource::MOCK_TIME),
        test_web_state_(std::make_unique<web::FakeWebState>()) {
    web_state_list_ = std::make_unique<WebStateList>(&web_state_list_delegate_);

    test_web_state_->SetCurrentURL(GURL("http://foo.com"));

    auto frames_manager = std::make_unique<web::FakeWebFramesManager>();
    frames_manager->AddWebFrame(web::FakeWebFrame::CreateMainWebFrame());
    test_web_state_->SetWebFramesManager(
        AutofillBottomSheetJavaScriptFeature::GetInstance()
            ->GetSupportedContentWorld(),
        std::move(frames_manager));

    consumer_ = OCMStrictProtocolMock(
        @protocol(PaymentsScanSaveAndFillOfferBottomSheetConsumer));

    autofill_client_ = std::make_unique<autofill::TestAutofillClientIOS>(
        test_web_state_.get(), nil);
  }

  ~PaymentsScanSaveAndFillOfferBottomSheetMediatorTest() override {
    EXPECT_OCMOCK_VERIFY(consumer_);
    [mediator_ disconnect];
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

  // Returns `FormActivityParams` targeting the default live main frame.
  autofill::FormActivityParams DefaultParams() {
    autofill::FormActivityParams params;
    params.frame_id = web::kMainFakeFrameId;
    return params;
  }

  // Creates a mediator with optional `params` and `suggestion`.
  void CreateMediator(
      std::optional<autofill::FormActivityParams> params = std::nullopt,
      std::optional<FormSuggestion*> suggestion = std::nullopt) {
    web::WebState* web_state = test_web_state_.get();
    web_state_list_->InsertWebState(
        std::move(test_web_state_),
        WebStateList::InsertionParams::Automatic().Activate());

    default_suggestion_ =
        suggestion.has_value() ? *suggestion : MakeSaveAndFillSuggestion();
    mediator_ = [[PaymentsScanSaveAndFillOfferBottomSheetMediator alloc]
        initWithParams:params ? std::move(*params) : DefaultParams()
              webState:web_state
            suggestion:default_suggestion_];
    mediator_.consumer = consumer_;
  }

  // Registers `web::kChildFakeFrameId` (and `web::kChildFakeFrameId2` when
  // `add_unrelated_child` is true) and creates `mediator_` targeting
  // `web::kChildFakeFrameId`.
  void CreateMediatorForChildFrame(bool add_unrelated_child = false) {
    GetWebFramesManager()->AddWebFrame(
        web::FakeWebFrame::CreateChildWebFrame());
    if (add_unrelated_child) {
      GetWebFramesManager()->AddWebFrame(web::FakeWebFrame::Create(
          web::kChildFakeFrameId2, /*is_main_frame=*/false));
    }
    autofill::FormActivityParams params;
    params.frame_id = web::kChildFakeFrameId;
    CreateMediator(params);
  }

  // Creates and installs a mock `FormInputSuggestionsProvider` on `mediator_`.
  id InstallProviderMock(bool strict = false) {
    id provider_mock =
        strict ? OCMStrictProtocolMock(@protocol(FormInputSuggestionsProvider))
               : OCMProtocolMock(@protocol(FormInputSuggestionsProvider));
    [mediator_ setProvider:provider_mock];
    return provider_mock;
  }

  // Creates and installs a strict delegate mock on `mediator_`.
  id InstallStrictDelegateMock() {
    id delegate_mock = OCMStrictProtocolMock(
        @protocol(PaymentsScanSaveAndFillOfferBottomSheetMediatorDelegate));
    mediator_.delegate = delegate_mock;
    return delegate_mock;
  }

  web::FakeWebFramesManager* GetWebFramesManager() {
    web::WebState* web_state = test_web_state_
                                   ? test_web_state_.get()
                                   : web_state_list_->GetActiveWebState();
    return static_cast<web::FakeWebFramesManager*>(
        AutofillBottomSheetJavaScriptFeature::GetInstance()
            ->GetWebFramesManager(web_state));
  }

  // Sets an expectation on `provider_mock` that `didSelectSuggestion:` is
  // called with the exact bound `default_suggestion_`.
  void ExpectSaveAndFillSuggestionSelection(id provider_mock) {
    FormSuggestion* expected_suggestion = default_suggestion_;
    // Use `ignoringNonObjectArgs` to safely mock over the C++ struct `params`.
    autofill::FormActivityParams dummy_params;
    [[[provider_mock expect] ignoringNonObjectArgs]
        didSelectSuggestion:[OCMArg checkWithBlock:^BOOL(
                                        FormSuggestion* suggestion) {
          return suggestion == expected_suggestion &&
                 suggestion.type ==
                     autofill::SuggestionType::kSaveAndFillCreditCardEntry;
        }]
                    atIndex:0
                     params:dummy_params
                 completion:nil];
  }

 protected:
  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<web::FakeWebState> test_web_state_;
  FakeWebStateListDelegate web_state_list_delegate_;
  std::unique_ptr<WebStateList> web_state_list_;
  id consumer_;
  FormSuggestion* default_suggestion_;
  PaymentsScanSaveAndFillOfferBottomSheetMediator* mediator_;
  std::unique_ptr<autofill::TestAutofillClientIOS> autofill_client_;
};

// Tests that `postDismissBlock` successfully forwards the scan card
// suggestion to the cross provider.
TEST_F(PaymentsScanSaveAndFillOfferBottomSheetMediatorTest, PostDismissBlock) {
  // Initialize the mediator before configuring its properties.
  CreateMediator();

  id providerMock = OCMProtocolMock(@protocol(FormInputSuggestionsProvider));
  [mediator_ setProvider:providerMock];

  ExpectSaveAndFillSuggestionSelection(providerMock);

  ProceduralBlock block = [mediator_ postDismissBlock];
  EXPECT_NE(nil, block);
  block();

  EXPECT_OCMOCK_VERIFY(providerMock);
}

TEST_F(PaymentsScanSaveAndFillOfferBottomSheetMediatorTest, ExitReasonLogging) {
  base::HistogramTester histogram_tester;
  CreateMediator();

  [mediator_ logExitReason:ScanCardSuggestionBottomSheetExitReason::kIgnore];
  histogram_tester.ExpectUniqueSample(
      "IOS.ScanCardBottomSheet.ExitReason",
      static_cast<int>(ScanCardSuggestionBottomSheetExitReason::kIgnore), 1);

  [mediator_
      logExitReason:ScanCardSuggestionBottomSheetExitReason::kAcceptSuggestion];
  histogram_tester.ExpectBucketCount(
      "IOS.ScanCardBottomSheet.ExitReason",
      static_cast<int>(
          ScanCardSuggestionBottomSheetExitReason::kAcceptSuggestion),
      1);
}

TEST_F(PaymentsScanSaveAndFillOfferBottomSheetMediatorTest,
       TimeToSelectionLogging) {
  base::HistogramTester histogram_tester;
  CreateMediator();

  [mediator_ scanCardBottomSheetViewDidAppear];

  const auto time_to_selection = base::Milliseconds(500);
  task_environment_.FastForwardBy(time_to_selection);

  [mediator_ didAcceptScanCardSuggestion];

  histogram_tester.ExpectTimeBucketCount(
      "IOS.ScanCardBottomSheet.TimeToSelection", time_to_selection, 1);
}

// Tests that `postDismissBlock` sets the `card_submitted_through_save_and_fill`
// flag only when acceptance actually dispatches (not on initial tap).
TEST_F(PaymentsScanSaveAndFillOfferBottomSheetMediatorTest,
       PostDismissBlockSetsCardSubmittedFlag) {
  CreateMediator();

  id provider_mock = InstallProviderMock();
  ExpectSaveAndFillSuggestionSelection(provider_mock);

  autofill::payments::PaymentsFormDataImporter& payments_importer =
      autofill_client_->GetFormDataImporter()->GetPaymentsFormDataImporter();
  EXPECT_FALSE(payments_importer.fetched_payments_data_context()
                   .card_submitted_through_save_and_fill);

  // Tap-time acceptance records metrics without prematurely mutating the
  // tab-scoped importer flag.
  [mediator_ didAcceptScanCardSuggestion];
  EXPECT_FALSE(payments_importer.fetched_payments_data_context()
                   .card_submitted_through_save_and_fill);

  ProceduralBlock block = [mediator_ postDismissBlock];
  ASSERT_NE(nil, block);
  block();

  EXPECT_TRUE(payments_importer.fetched_payments_data_context()
                  .card_submitted_through_save_and_fill);
  EXPECT_OCMOCK_VERIFY(provider_mock);
}

// Tests that `didCancelScanCardSuggestion` sets the
// card_submitted_through_save_and_fill flag.
TEST_F(PaymentsScanSaveAndFillOfferBottomSheetMediatorTest,
       DidCancelScanCardSuggestionSetsFlag) {
  CreateMediator();

  autofill::payments::PaymentsFormDataImporter& payments_importer =
      autofill_client_->GetFormDataImporter()->GetPaymentsFormDataImporter();
  EXPECT_FALSE(payments_importer.fetched_payments_data_context()
                   .card_submitted_through_save_and_fill);

  [mediator_ didCancelScanCardSuggestion];

  EXPECT_TRUE(payments_importer.fetched_payments_data_context()
                  .card_submitted_through_save_and_fill);
}

// Tests that removing the triggering subframe invalidates the mediator,
// requests dismissal once, and suppresses post-dismiss selection, accept
// latency logging, and cancel state.
TEST_F(PaymentsScanSaveAndFillOfferBottomSheetMediatorTest,
       DismissesAndInvalidatesOnTriggeringFrameUnavailable) {
  base::HistogramTester histogram_tester;
  CreateMediatorForChildFrame();
  InstallProviderMock();
  id delegate_mock = InstallStrictDelegateMock();

  [mediator_ scanCardBottomSheetViewDidAppear];

  OCMExpect([delegate_mock
      paymentsScanSaveAndFillOfferBottomSheetMediatorDidRequestDismissal:
          mediator_]);
  GetWebFramesManager()->RemoveWebFrame(web::kChildFakeFrameId);

  // Subsequent invalidation events must not request dismissal a second time.
  auto* fake_web_state =
      static_cast<web::FakeWebState*>(web_state_list_->GetActiveWebState());
  fake_web_state->OnRenderProcessGone();

  EXPECT_OCMOCK_VERIFY(delegate_mock);
  EXPECT_EQ(nil, [mediator_ postDismissBlock]);

  [mediator_ didAcceptScanCardSuggestion];
  histogram_tester.ExpectTotalCount("IOS.ScanCardBottomSheet.TimeToSelection",
                                    0);

  [mediator_ didCancelScanCardSuggestion];
  autofill::payments::PaymentsFormDataImporter& payments_importer =
      autofill_client_->GetFormDataImporter()->GetPaymentsFormDataImporter();
  EXPECT_FALSE(payments_importer.fetched_payments_data_context()
                   .card_submitted_through_save_and_fill);
}

// Tests that initializing the mediator when the triggering frame is already
// unavailable marks the fill context invalidated.
TEST_F(PaymentsScanSaveAndFillOfferBottomSheetMediatorTest,
       InvalidatesAtInitWhenTriggeringFrameAlreadyUnavailable) {
  autofill::FormActivityParams params;
  params.frame_id = web::kChildFakeFrameId;
  CreateMediator(params);
  InstallProviderMock();

  EXPECT_EQ(nil, [mediator_ postDismissBlock]);
}

// Tests that removing an unrelated subframe does not dismiss or invalidate the
// mediator for the live triggering frame.
TEST_F(PaymentsScanSaveAndFillOfferBottomSheetMediatorTest,
       PreservesContextWhenUnrelatedFrameUnavailable) {
  CreateMediatorForChildFrame(/*add_unrelated_child=*/true);
  id provider_mock = InstallProviderMock();
  id delegate_mock = InstallStrictDelegateMock();

  OCMReject([delegate_mock
      paymentsScanSaveAndFillOfferBottomSheetMediatorDidRequestDismissal:
          mediator_]);
  GetWebFramesManager()->RemoveWebFrame(web::kChildFakeFrameId2);

  ExpectSaveAndFillSuggestionSelection(provider_mock);

  ProceduralBlock block = [mediator_ postDismissBlock];
  ASSERT_NE(nil, block);
  block();

  EXPECT_OCMOCK_VERIFY(delegate_mock);
  EXPECT_OCMOCK_VERIFY(provider_mock);
}

// Tests that a previously returned `postDismissBlock` does not dispatch the
// suggestion if the originating frame becomes unavailable before it executes.
TEST_F(PaymentsScanSaveAndFillOfferBottomSheetMediatorTest,
       PostDismissBlockAbortsWhenFrameUnavailableBeforeInvocation) {
  CreateMediatorForChildFrame();
  id provider_mock = InstallProviderMock(/*strict=*/true);

  ProceduralBlock block = [mediator_ postDismissBlock];
  ASSERT_NE(nil, block);

  // Remove the originating frame before the dismiss animation completion runs.
  GetWebFramesManager()->RemoveWebFrame(web::kChildFakeFrameId);
  block();

  autofill::payments::PaymentsFormDataImporter& payments_importer =
      autofill_client_->GetFormDataImporter()->GetPaymentsFormDataImporter();
  EXPECT_FALSE(payments_importer.fetched_payments_data_context()
                   .card_submitted_through_save_and_fill);
  EXPECT_OCMOCK_VERIFY(provider_mock);
}

// Tests that same-document and uncommitted navigations preserve the context,
// while cross-document navigation invalidates the mediator and requests
// dismissal.
TEST_F(PaymentsScanSaveAndFillOfferBottomSheetMediatorTest,
       DismissesAndInvalidatesOnCrossDocumentNavigation) {
  CreateMediatorForChildFrame();
  InstallProviderMock();
  id delegate_mock = InstallStrictDelegateMock();

  auto* fake_web_state =
      static_cast<web::FakeWebState*>(web_state_list_->GetActiveWebState());

  // Same-document navigation must not dismiss.
  web::FakeNavigationContext same_doc_context;
  same_doc_context.SetIsSameDocument(true);
  same_doc_context.SetHasCommitted(true);
  fake_web_state->OnNavigationStarted(&same_doc_context);
  fake_web_state->OnNavigationFinished(&same_doc_context);
  EXPECT_NE(nil, [mediator_ postDismissBlock]);

  // Uncommitted cross-document navigation finish must not dismiss.
  web::FakeNavigationContext uncommitted_context;
  uncommitted_context.SetIsSameDocument(false);
  uncommitted_context.SetHasCommitted(false);
  fake_web_state->OnNavigationFinished(&uncommitted_context);
  EXPECT_NE(nil, [mediator_ postDismissBlock]);

  // Cross-document navigation start must dismiss and invalidate.
  OCMExpect([delegate_mock
      paymentsScanSaveAndFillOfferBottomSheetMediatorDidRequestDismissal:
          mediator_]);
  web::FakeNavigationContext cross_doc_context;
  cross_doc_context.SetIsSameDocument(false);
  fake_web_state->OnNavigationStarted(&cross_doc_context);

  EXPECT_OCMOCK_VERIFY(delegate_mock);
  EXPECT_EQ(nil, [mediator_ postDismissBlock]);
}

// Tests that a committed cross-document navigation finish invalidates the
// mediator and requests dismissal.
TEST_F(PaymentsScanSaveAndFillOfferBottomSheetMediatorTest,
       DismissesAndInvalidatesOnCommittedCrossDocumentNavigationFinished) {
  CreateMediatorForChildFrame();
  InstallProviderMock();
  id delegate_mock = InstallStrictDelegateMock();

  auto* fake_web_state =
      static_cast<web::FakeWebState*>(web_state_list_->GetActiveWebState());
  OCMExpect([delegate_mock
      paymentsScanSaveAndFillOfferBottomSheetMediatorDidRequestDismissal:
          mediator_]);
  web::FakeNavigationContext cross_doc_context;
  cross_doc_context.SetIsSameDocument(false);
  cross_doc_context.SetHasCommitted(true);
  fake_web_state->OnNavigationFinished(&cross_doc_context);

  EXPECT_OCMOCK_VERIFY(delegate_mock);
  EXPECT_EQ(nil, [mediator_ postDismissBlock]);
}

// Tests that renderer process termination invalidates the mediator and requests
// dismissal.
TEST_F(PaymentsScanSaveAndFillOfferBottomSheetMediatorTest,
       DismissesAndInvalidatesOnRenderProcessGone) {
  CreateMediatorForChildFrame();
  InstallProviderMock();
  id delegate_mock = InstallStrictDelegateMock();

  auto* fake_web_state =
      static_cast<web::FakeWebState*>(web_state_list_->GetActiveWebState());
  OCMExpect([delegate_mock
      paymentsScanSaveAndFillOfferBottomSheetMediatorDidRequestDismissal:
          mediator_]);
  fake_web_state->OnRenderProcessGone();

  EXPECT_OCMOCK_VERIFY(delegate_mock);
  EXPECT_EQ(nil, [mediator_ postDismissBlock]);
}

// Tests that `-disconnect` invalidates the mediator and clears its delegate so
// later lifecycle events do not request dismissal.
TEST_F(PaymentsScanSaveAndFillOfferBottomSheetMediatorTest,
       DisconnectInvalidatesAndStopsObserving) {
  CreateMediatorForChildFrame();
  InstallProviderMock();
  id delegate_mock = InstallStrictDelegateMock();

  [mediator_ disconnect];

  GetWebFramesManager()->RemoveWebFrame(web::kChildFakeFrameId);
  auto* fake_web_state =
      static_cast<web::FakeWebState*>(web_state_list_->GetActiveWebState());
  fake_web_state->OnRenderProcessGone();

  EXPECT_OCMOCK_VERIFY(delegate_mock);
  EXPECT_EQ(nil, mediator_.delegate);
  EXPECT_EQ(nil, [mediator_ postDismissBlock]);
}

// Tests that destroying the associated `WebState` disconnects observations,
// invalidates the mediator, and requests dismissal without crashing.
TEST_F(PaymentsScanSaveAndFillOfferBottomSheetMediatorTest,
       DismissesAndInvalidatesOnWebStateDestroyed) {
  CreateMediator();
  id delegate_mock = InstallStrictDelegateMock();

  OCMExpect([delegate_mock
      paymentsScanSaveAndFillOfferBottomSheetMediatorDidRequestDismissal:
          mediator_]);

  autofill_client_.reset();
  web_state_list_.reset();

  EXPECT_OCMOCK_VERIFY(delegate_mock);
  EXPECT_EQ(nil, [mediator_ postDismissBlock]);
}

// Tests that initializing the mediator with an empty `frame_id` fails closed.
TEST_F(PaymentsScanSaveAndFillOfferBottomSheetMediatorTest,
       InvalidatesAtInitWhenFrameIdEmpty) {
  autofill::FormActivityParams params;
  CreateMediator(params);

  InstallProviderMock();

  EXPECT_EQ(nil, [mediator_ postDismissBlock]);
}

// Tests that initializing the mediator with a null `WebState` fails closed.
TEST_F(PaymentsScanSaveAndFillOfferBottomSheetMediatorTest,
       InvalidatesAtInitWhenWebStateNull) {
  mediator_ = [[PaymentsScanSaveAndFillOfferBottomSheetMediator alloc]
      initWithParams:DefaultParams()
            webState:nullptr
          suggestion:MakeSaveAndFillSuggestion()];
  mediator_.consumer = consumer_;

  InstallProviderMock();

  EXPECT_EQ(nil, [mediator_ postDismissBlock]);
}

// Tests that initializing the mediator when `WebFramesManager` is unavailable
// fails closed.
TEST_F(PaymentsScanSaveAndFillOfferBottomSheetMediatorTest,
       InvalidatesAtInitWhenFramesManagerMissing) {
  auto web_state_without_frames_manager = std::make_unique<web::FakeWebState>();
  web::WebState* web_state = web_state_without_frames_manager.get();
  web_state_list_->InsertWebState(
      std::move(web_state_without_frames_manager),
      WebStateList::InsertionParams::Automatic().Activate());
  mediator_ = [[PaymentsScanSaveAndFillOfferBottomSheetMediator alloc]
      initWithParams:DefaultParams()
            webState:web_state
          suggestion:MakeSaveAndFillSuggestion()];
  mediator_.consumer = consumer_;

  InstallProviderMock();

  EXPECT_EQ(nil, [mediator_ postDismissBlock]);
}

// Tests that initializing the mediator with a nil `suggestion` fails closed.
TEST_F(PaymentsScanSaveAndFillOfferBottomSheetMediatorTest,
       InvalidatesAtInitWhenSuggestionNil) {
  CreateMediator(/*params=*/std::nullopt,
                 /*suggestion=*/std::make_optional<FormSuggestion*>(nil));

  InstallProviderMock();

  EXPECT_EQ(nil, [mediator_ postDismissBlock]);
}
