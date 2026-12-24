// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "components/autofill/ios/browser/autofill_suggestion_controller_ios.h"

#import <memory>

#import "base/memory/raw_ptr.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/task_environment.h"
#import "base/time/time.h"
#import "components/autofill/core/browser/metrics/autofill_metrics.h"
#import "components/autofill/core/browser/suggestions/suggestion.h"
#import "components/autofill/core/browser/suggestions/suggestion_hiding_reason.h"
#import "components/autofill/core/browser/suggestions/suggestion_type.h"
#import "components/autofill/core/browser/ui/mock_autofill_suggestion_delegate.h"
#import "components/autofill/core/common/unique_ids.h"
#import "components/autofill/ios/browser/autofill_suggestion_controller_observer_bridge.h"
#import "components/autofill/ios/browser/autofill_util.h"
#import "ios/web/public/test/fakes/fake_web_frame.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

@interface FakeSuggestionControllerObserver
    : NSObject <AutofillSuggestionControllerObserving>
@property(nonatomic, assign) int changeCount;
@property(nonatomic, assign)
    autofill::AutofillSuggestionControllerIOS* lastController;
@end

@implementation FakeSuggestionControllerObserver {
  raw_ptr<autofill::AutofillSuggestionControllerIOS> _lastController;
}

- (autofill::AutofillSuggestionControllerIOS*)lastController {
  return _lastController.get();
}

- (void)setLastController:
    (autofill::AutofillSuggestionControllerIOS*)lastController {
  _lastController = lastController;
}

- (void)suggestionControllerDidChange:
    (autofill::AutofillSuggestionControllerIOS*)controller {
  self.changeCount += 1;
  self.lastController = controller;
}

@end

namespace autofill {
namespace {

using ::testing::_;
using ::testing::ElementsAre;
using ::testing::Field;
using ::testing::InSequence;
using ::testing::MockFunction;
using ::testing::NiceMock;
using ::testing::Return;

class MockObserver : public AutofillSuggestionControllerIOS::Observer {
 public:
  MOCK_METHOD(void,
              OnSuggestionsShown,
              (AutofillSuggestionControllerIOS*),
              (override));
  MOCK_METHOD(void,
              OnSuggestionsUpdated,
              (AutofillSuggestionControllerIOS*),
              (override));
  MOCK_METHOD(void,
              OnSuggestionsHidden,
              (AutofillSuggestionControllerIOS*, SuggestionHidingReason),
              (override));
};

class AutofillSuggestionControllerIOSTest : public PlatformTest {
 public:
  AutofillSuggestionControllerIOSTest()
      : task_environment_(base::test::TaskEnvironment::TimeSource::MOCK_TIME) {
    ON_CALL(mock_delegate_, GetMainFillingProduct())
        .WillByDefault(Return(FillingProduct::kAddress));
  }

 protected:
  std::vector<Suggestion> CreateTestSuggestions() {
    std::vector<Suggestion> suggestions;
    suggestions.emplace_back(u"John Doe", SuggestionType::kAddressEntry);
    suggestions.emplace_back(u"Jane Doe", SuggestionType::kAddressEntry);
    return suggestions;
  }

  // Returns the id of the field with `renderer_id` in the main fake frame.
  FieldGlobalId MainFrameFieldId(FieldRendererId renderer_id) {
    return FieldGlobalId(
        LocalFrameToken(*DeserializeJavaScriptFrameId(web::kMainFakeFrameId)),
        renderer_id);
  }

  FieldGlobalId test_field_id() { return MainFrameFieldId(FieldRendererId(1)); }
  FormGlobalId test_form_id() { return FormGlobalId(); }

  base::test::TaskEnvironment task_environment_;
  base::HistogramTester histogram_tester_;
  NiceMock<MockAutofillSuggestionDelegate> mock_delegate_;
  AutofillSuggestionControllerIOS controller_;
};

// Tests unique session ID generation and association during Show/Hide.
TEST_F(AutofillSuggestionControllerIOSTest, SessionIdGenerationAndPersistence) {
  EXPECT_FALSE(controller_.is_showing());
  EXPECT_EQ(controller_.GetUiSessionId(), std::nullopt);

  auto session_id = GenerateSuggestionUiSessionId();
  EXPECT_EQ(controller_.Show(
                CreateTestSuggestions(),
                AutofillSuggestionTriggerSource::kFormControlElementClicked,
                mock_delegate_.GetWeakPtr(), test_form_id(), test_field_id(),
                session_id),
            session_id);

  EXPECT_TRUE(controller_.is_showing());
  EXPECT_EQ(controller_.GetUiSessionId(), session_id);

  controller_.Hide(SuggestionHidingReason::kUserAborted);

  EXPECT_FALSE(controller_.is_showing());
  EXPECT_EQ(controller_.GetUiSessionId(), std::nullopt);
}

// Tests that `Show()` notifies the delegate and sets suggestion data.
TEST_F(AutofillSuggestionControllerIOSTest, ShowNotifiesDelegateAndSetsState) {
  EXPECT_CALL(mock_delegate_, OnSuggestionsShown(_, _));
  EXPECT_CALL(mock_delegate_, GetMainFillingProduct())
      .WillRepeatedly(Return(FillingProduct::kAddress));

  controller_.Show(CreateTestSuggestions(),
                   AutofillSuggestionTriggerSource::kFormControlElementClicked,
                   mock_delegate_.GetWeakPtr(), test_form_id(),
                   test_field_id());

  ASSERT_EQ(controller_.suggestions().size(), 2u);
  EXPECT_EQ(controller_.suggestions()[0].main_text.value, u"John Doe");
  EXPECT_EQ(controller_.suggestions()[1].main_text.value, u"Jane Doe");
  EXPECT_EQ(controller_.GetMainFillingProduct(), FillingProduct::kAddress);
}

// Tests that `Hide()` informs the delegate and emits metrics.
TEST_F(AutofillSuggestionControllerIOSTest, HideNotifiesDelegate) {
  EXPECT_CALL(mock_delegate_, GetMainFillingProduct())
      .WillRepeatedly(Return(FillingProduct::kAddress));

  controller_.Show(CreateTestSuggestions(),
                   AutofillSuggestionTriggerSource::kFormControlElementClicked,
                   mock_delegate_.GetWeakPtr(), test_form_id(),
                   test_field_id());

  EXPECT_CALL(mock_delegate_,
              OnSuggestionsHidden(SuggestionHidingReason::kAcceptSuggestion));

  controller_.Hide(SuggestionHidingReason::kAcceptSuggestion);

  EXPECT_FALSE(controller_.is_showing());
  EXPECT_TRUE(controller_.suggestions().empty());
  histogram_tester_.ExpectUniqueSample(
      "Autofill.PopupHidingReason.Address",
      SuggestionHidingReason::kAcceptSuggestion, 1);
}

// Tests that calling `Hide()` when not showing is a safe no-op.
TEST_F(AutofillSuggestionControllerIOSTest, HideWhenNotShowingIsNoOp) {
  EXPECT_CALL(mock_delegate_, OnSuggestionsHidden(_)).Times(0);

  controller_.Hide(SuggestionHidingReason::kUserAborted);
}

// Tests that the 500ms tapjacking barrier blocks early taps.
TEST_F(AutofillSuggestionControllerIOSTest, TapjackingBarrierBlocksEarlyTaps) {
  MockFunction<void()> check;
  {
    InSequence s;
    EXPECT_CALL(check, Call);
    EXPECT_CALL(mock_delegate_, DidAcceptSuggestion(_, _, _, _));
  }

  controller_.Show(CreateTestSuggestions(),
                   AutofillSuggestionTriggerSource::kFormControlElementClicked,
                   mock_delegate_.GetWeakPtr(), test_form_id(),
                   test_field_id());
  controller_.NotifyShown(*controller_.GetUiSessionId());

  controller_.AcceptSuggestion(0,
                               AutofillMetrics::SuggestionAcceptedMethod::kTap);

  task_environment_.FastForwardBy(base::Milliseconds(200));
  controller_.AcceptSuggestion(0,
                               AutofillMetrics::SuggestionAcceptedMethod::kTap);

  task_environment_.FastForwardBy(base::Milliseconds(300));
  check.Call();
  controller_.AcceptSuggestion(0,
                               AutofillMetrics::SuggestionAcceptedMethod::kTap);
}

// Tests that re-showing suggestions for another field resets the 500ms lockout.
TEST_F(AutofillSuggestionControllerIOSTest,
       ReshowSuggestionsResetsAcceptanceThreshold) {
  MockFunction<void()> check;
  {
    InSequence s;
    EXPECT_CALL(check, Call);
    EXPECT_CALL(mock_delegate_, DidAcceptSuggestion(_, _, _, _));
  }

  controller_.Show(CreateTestSuggestions(),
                   AutofillSuggestionTriggerSource::kFormControlElementClicked,
                   mock_delegate_.GetWeakPtr(), FormGlobalId(),
                   MainFrameFieldId(FieldRendererId(1)));
  controller_.NotifyShown(*controller_.GetUiSessionId());
  task_environment_.FastForwardBy(base::Milliseconds(400));

  controller_.Show(CreateTestSuggestions(),
                   AutofillSuggestionTriggerSource::kFormControlElementClicked,
                   mock_delegate_.GetWeakPtr(), FormGlobalId(),
                   MainFrameFieldId(FieldRendererId(2)));
  controller_.NotifyShown(*controller_.GetUiSessionId());

  controller_.AcceptSuggestion(0,
                               AutofillMetrics::SuggestionAcceptedMethod::kTap);

  task_environment_.FastForwardBy(base::Milliseconds(500));
  check.Call();
  controller_.AcceptSuggestion(0,
                               AutofillMetrics::SuggestionAcceptedMethod::kTap);
}

// Tests that the testing override allows immediate acceptance once rendered.
TEST_F(AutofillSuggestionControllerIOSTest,
       TestingThresholdOverrideAllowsImmediateAcceptance) {
  controller_.SetDisableThresholdForTesting(true);

  EXPECT_CALL(mock_delegate_, DidAcceptSuggestion(_, _, _, _));

  controller_.Show(CreateTestSuggestions(),
                   AutofillSuggestionTriggerSource::kFormControlElementClicked,
                   mock_delegate_.GetWeakPtr(), test_form_id(),
                   test_field_id());
  controller_.NotifyShown(*controller_.GetUiSessionId());

  controller_.AcceptSuggestion(0,
                               AutofillMetrics::SuggestionAcceptedMethod::kTap);
}

// Tests that a defensive copy prevents UAF on re-entrant delegate hide.
TEST_F(AutofillSuggestionControllerIOSTest,
       AcceptSuggestionDefensiveCopyProtectsAgainstUAF) {
  controller_.Show(CreateTestSuggestions(),
                   AutofillSuggestionTriggerSource::kFormControlElementClicked,
                   mock_delegate_.GetWeakPtr(), test_form_id(),
                   test_field_id());
  controller_.NotifyShown(*controller_.GetUiSessionId());
  task_environment_.FastForwardBy(base::Milliseconds(500));

  EXPECT_CALL(mock_delegate_, DidAcceptSuggestion(_, _, _, _))
      .WillOnce([this](const Suggestion& suggestion, const auto&,
                       const FormGlobalId&, const FieldGlobalId&) {
        controller_.Hide(SuggestionHidingReason::kAcceptSuggestion);
        EXPECT_EQ(suggestion.main_text.value, u"John Doe");
      });

  controller_.AcceptSuggestion(0,
                               AutofillMetrics::SuggestionAcceptedMethod::kTap);
  EXPECT_FALSE(controller_.is_showing());
}

// Tests that unacceptable suggestions are rejected.
TEST_F(AutofillSuggestionControllerIOSTest,
       DoesNotAcceptUnacceptableSuggestions) {
  std::vector<Suggestion> suggestions;
  Suggestion suggestion(u"Unacceptable", SuggestionType::kAutocompleteEntry);
  suggestion.acceptability =
      Suggestion::Acceptability::kSelectableButUnacceptable;
  suggestions.push_back(std::move(suggestion));

  controller_.Show(std::move(suggestions),
                   AutofillSuggestionTriggerSource::kFormControlElementClicked,
                   mock_delegate_.GetWeakPtr(), test_form_id(),
                   test_field_id());
  controller_.NotifyShown(*controller_.GetUiSessionId());
  task_environment_.FastForwardBy(base::Milliseconds(500));

  EXPECT_CALL(mock_delegate_, DidAcceptSuggestion(_, _, _, _)).Times(0);
  controller_.AcceptSuggestion(0,
                               AutofillMetrics::SuggestionAcceptedMethod::kTap);
}

// Tests that out-of-bounds indices are safely handled.
TEST_F(AutofillSuggestionControllerIOSTest, InvalidIndexAcceptanceIsSafeNoOp) {
  controller_.Show(CreateTestSuggestions(),
                   AutofillSuggestionTriggerSource::kFormControlElementClicked,
                   mock_delegate_.GetWeakPtr(), test_form_id(),
                   test_field_id());
  controller_.NotifyShown(*controller_.GetUiSessionId());
  task_environment_.FastForwardBy(base::Milliseconds(500));

  EXPECT_CALL(mock_delegate_, DidAcceptSuggestion(_, _, _, _)).Times(0);
  controller_.AcceptSuggestion(-1,
                               AutofillMetrics::SuggestionAcceptedMethod::kTap);
  controller_.AcceptSuggestion(99,
                               AutofillMetrics::SuggestionAcceptedMethod::kTap);
}

// Tests that UMA metrics are recorded on accepted suggestion.
TEST_F(AutofillSuggestionControllerIOSTest,
       UmaMetricsRecordedOnAcceptanceAndHiding) {
  controller_.Show(CreateTestSuggestions(),
                   AutofillSuggestionTriggerSource::kFormControlElementClicked,
                   mock_delegate_.GetWeakPtr(), test_form_id(),
                   test_field_id());
  controller_.NotifyShown(*controller_.GetUiSessionId());
  task_environment_.FastForwardBy(base::Milliseconds(500));

  controller_.AcceptSuggestion(0,
                               AutofillMetrics::SuggestionAcceptedMethod::kTap);

  histogram_tester_.ExpectUniqueSample(
      "Autofill.SuggestionAccepted.Method",
      AutofillMetrics::SuggestionAcceptedMethod::kTap, 1);
}

// Tests that delegate destruction is handled gracefully.
TEST_F(AutofillSuggestionControllerIOSTest,
       DelegateDestructionHandledGracefully) {
  auto local_delegate =
      std::make_unique<NiceMock<MockAutofillSuggestionDelegate>>();
  controller_.Show(CreateTestSuggestions(),
                   AutofillSuggestionTriggerSource::kFormControlElementClicked,
                   local_delegate->GetWeakPtr(), test_form_id(),
                   test_field_id());
  controller_.NotifyShown(*controller_.GetUiSessionId());

  local_delegate.reset();

  task_environment_.FastForwardBy(base::Milliseconds(500));
  EXPECT_FALSE(controller_.AcceptSuggestion(
      0, AutofillMetrics::SuggestionAcceptedMethod::kTap));
  controller_.Hide(SuggestionHidingReason::kUserAborted);
}

// Tests that observers are notified of each suggestion data change.
TEST_F(AutofillSuggestionControllerIOSTest, ObserversNotifiedOfChanges) {
  NiceMock<MockObserver> observer;
  controller_.AddObserver(&observer);

  {
    InSequence s;
    EXPECT_CALL(observer, OnSuggestionsShown(&controller_));
    EXPECT_CALL(observer, OnSuggestionsUpdated(&controller_));
    EXPECT_CALL(observer,
                OnSuggestionsHidden(&controller_,
                                    SuggestionHidingReason::kUserAborted));
  }
  controller_.Show(CreateTestSuggestions(),
                   AutofillSuggestionTriggerSource::kFormControlElementClicked,
                   mock_delegate_.GetWeakPtr(), test_form_id(),
                   test_field_id());
  controller_.UpdateSuggestions(
      CreateTestSuggestions(), FillingProduct::kAddress,
      AutofillSuggestionTriggerSource::kFormControlElementClicked);
  controller_.Hide(SuggestionHidingReason::kUserAborted);

  controller_.RemoveObserver(&observer);
}

// Tests that observers read the already cleared state when notified of a hide.
TEST_F(AutofillSuggestionControllerIOSTest, ObserversReadClearedStateOnHide) {
  NiceMock<MockObserver> observer;
  controller_.AddObserver(&observer);
  controller_.Show(CreateTestSuggestions(),
                   AutofillSuggestionTriggerSource::kFormControlElementClicked,
                   mock_delegate_.GetWeakPtr(), test_form_id(),
                   test_field_id());

  bool was_showing_when_notified = true;
  EXPECT_CALL(observer, OnSuggestionsHidden)
      .WillOnce([&](AutofillSuggestionControllerIOS* controller,
                    SuggestionHidingReason reason) {
        was_showing_when_notified = controller->is_showing();
      });
  controller_.Hide(SuggestionHidingReason::kUserAborted);

  EXPECT_FALSE(was_showing_when_notified);
  controller_.RemoveObserver(&observer);
}

// Tests that hiding or updating while not showing doesn't notify observers.
TEST_F(AutofillSuggestionControllerIOSTest, NoNotificationWhenNotShowing) {
  NiceMock<MockObserver> observer;
  controller_.AddObserver(&observer);

  EXPECT_CALL(observer, OnSuggestionsUpdated).Times(0);
  EXPECT_CALL(observer, OnSuggestionsHidden).Times(0);
  controller_.UpdateSuggestions(
      CreateTestSuggestions(), FillingProduct::kAddress,
      AutofillSuggestionTriggerSource::kFormControlElementClicked);
  controller_.Hide(SuggestionHidingReason::kUserAborted);

  controller_.RemoveObserver(&observer);
}

// Tests that a removed observer is no longer notified.
TEST_F(AutofillSuggestionControllerIOSTest, RemovedObserverNotNotified) {
  NiceMock<MockObserver> observer;
  controller_.AddObserver(&observer);
  controller_.RemoveObserver(&observer);

  EXPECT_CALL(observer, OnSuggestionsShown).Times(0);
  controller_.Show(CreateTestSuggestions(),
                   AutofillSuggestionTriggerSource::kFormControlElementClicked,
                   mock_delegate_.GetWeakPtr(), test_form_id(),
                   test_field_id());
}

// Tests that Undo is ordered first on `Show()` and `UpdateSuggestions()`.
TEST_F(AutofillSuggestionControllerIOSTest, UndoSuggestionOrderedFirst) {
  std::vector<Suggestion> suggestions = CreateTestSuggestions();
  suggestions.emplace_back(u"Undo", SuggestionType::kUndo);

  controller_.Show(
      suggestions, AutofillSuggestionTriggerSource::kFormControlElementClicked,
      mock_delegate_.GetWeakPtr(), test_form_id(), test_field_id());
  EXPECT_THAT(
      controller_.suggestions(),
      ElementsAre(Field(&Suggestion::type, SuggestionType::kUndo),
                  Field(&Suggestion::type, SuggestionType::kAddressEntry),
                  Field(&Suggestion::type, SuggestionType::kAddressEntry)));
  EXPECT_EQ(controller_.suggestions()[1].main_text.value, u"John Doe");

  controller_.UpdateSuggestions(
      suggestions, FillingProduct::kAddress,
      AutofillSuggestionTriggerSource::kFormControlElementClicked);
  EXPECT_EQ(controller_.suggestions()[0].type, SuggestionType::kUndo);
  EXPECT_EQ(controller_.suggestions()[1].main_text.value, u"John Doe");
}

// Tests that `AcceptSuggestion()` returns true only when forwarded.
TEST_F(AutofillSuggestionControllerIOSTest, AcceptSuggestionReturnsAccepted) {
  controller_.Show(CreateTestSuggestions(),
                   AutofillSuggestionTriggerSource::kFormControlElementClicked,
                   mock_delegate_.GetWeakPtr(), test_form_id(),
                   test_field_id());
  controller_.NotifyShown(*controller_.GetUiSessionId());
  EXPECT_FALSE(controller_.AcceptSuggestion(
      0, AutofillMetrics::SuggestionAcceptedMethod::kTap));

  task_environment_.FastForwardBy(base::Milliseconds(500));
  EXPECT_TRUE(controller_.AcceptSuggestion(
      0, AutofillMetrics::SuggestionAcceptedMethod::kTap));
}

// Tests that `Show()` with empty suggestions hides the showing suggestions.
TEST_F(AutofillSuggestionControllerIOSTest, ShowWithoutSuggestionsHides) {
  controller_.Show(CreateTestSuggestions(),
                   AutofillSuggestionTriggerSource::kFormControlElementClicked,
                   mock_delegate_.GetWeakPtr(), test_form_id(),
                   test_field_id());

  EXPECT_CALL(mock_delegate_, OnSuggestionsShown).Times(0);
  EXPECT_CALL(mock_delegate_,
              OnSuggestionsHidden(SuggestionHidingReason::kNoSuggestions));
  controller_.Show(
      {}, AutofillSuggestionTriggerSource::kFormControlElementClicked,
      mock_delegate_.GetWeakPtr(), test_form_id(), test_field_id());

  EXPECT_FALSE(controller_.is_showing());
  EXPECT_EQ(controller_.GetUiSessionId(), std::nullopt);
}

// Tests that unchanged re-shows for the same field/delegate keep the timer.
TEST_F(AutofillSuggestionControllerIOSTest,
       ReshowForSameFieldKeepsAcceptanceThreshold) {
  const FieldGlobalId field_id = MainFrameFieldId(FieldRendererId(1));
  const auto first_session_id = controller_.Show(
      CreateTestSuggestions(),
      AutofillSuggestionTriggerSource::kFormControlElementClicked,
      mock_delegate_.GetWeakPtr(), FormGlobalId(), field_id);
  controller_.NotifyShown(first_session_id);
  task_environment_.FastForwardBy(base::Milliseconds(500));

  EXPECT_CALL(mock_delegate_, OnSuggestionsHidden).Times(0);
  const auto second_session_id = controller_.Show(
      CreateTestSuggestions(),
      AutofillSuggestionTriggerSource::kFormControlElementClicked,
      mock_delegate_.GetWeakPtr(), FormGlobalId(), field_id);
  controller_.NotifyShown(second_session_id);

  EXPECT_EQ(controller_.GetUiSessionId(), second_session_id);
  EXPECT_CALL(mock_delegate_, DidAcceptSuggestion(_, _, _, field_id));
  EXPECT_TRUE(controller_.AcceptSuggestion(
      0, AutofillMetrics::SuggestionAcceptedMethod::kTap));
  // The controller hides the showing suggestions on destruction.
  testing::Mock::VerifyAndClearExpectations(&mock_delegate_);
}

// Tests that changed re-shows for the same field/delegate restart the timer.
TEST_F(AutofillSuggestionControllerIOSTest,
       ReshowForSameFieldWithChangedSuggestionsResetsAcceptanceThreshold) {
  const FieldGlobalId field_id = MainFrameFieldId(FieldRendererId(1));
  const auto first_session_id = controller_.Show(
      CreateTestSuggestions(),
      AutofillSuggestionTriggerSource::kFormControlElementClicked,
      mock_delegate_.GetWeakPtr(), FormGlobalId(), field_id);
  controller_.NotifyShown(first_session_id);
  task_environment_.FastForwardBy(base::Milliseconds(500));

  const auto second_session_id = controller_.Show(
      {Suggestion(u"Other User", SuggestionType::kAddressEntry)},
      AutofillSuggestionTriggerSource::kFormControlElementClicked,
      mock_delegate_.GetWeakPtr(), FormGlobalId(), field_id);
  controller_.NotifyShown(second_session_id);

  EXPECT_CALL(mock_delegate_, DidAcceptSuggestion(_, _, _, _)).Times(0);
  EXPECT_FALSE(controller_.AcceptSuggestion(
      0, AutofillMetrics::SuggestionAcceptedMethod::kTap));

  task_environment_.FastForwardBy(base::Milliseconds(500));
  EXPECT_CALL(mock_delegate_, DidAcceptSuggestion(_, _, _, field_id));
  EXPECT_TRUE(controller_.AcceptSuggestion(
      0, AutofillMetrics::SuggestionAcceptedMethod::kTap));
  testing::Mock::VerifyAndClearExpectations(&mock_delegate_);
}

// Tests that switching delegates closes the old session and resets the timer.
TEST_F(AutofillSuggestionControllerIOSTest,
       ShowForSameFieldWithDifferentDelegateResetsAcceptanceThreshold) {
  const FieldGlobalId field_id = MainFrameFieldId(FieldRendererId(1));
  const auto first_session_id = controller_.Show(
      CreateTestSuggestions(),
      AutofillSuggestionTriggerSource::kFormControlElementClicked,
      mock_delegate_.GetWeakPtr(), FormGlobalId(), field_id);
  controller_.NotifyShown(first_session_id);
  task_environment_.FastForwardBy(base::Milliseconds(500));

  NiceMock<MockAutofillSuggestionDelegate> other_delegate;
  EXPECT_CALL(mock_delegate_,
              OnSuggestionsHidden(SuggestionHidingReason::kViewDestroyed));
  EXPECT_CALL(other_delegate, OnSuggestionsShown(_, _));

  const auto second_session_id =
      controller_.Show({Suggestion(u"user", SuggestionType::kPasswordEntry)},
                       AutofillSuggestionTriggerSource::kiOS,
                       other_delegate.GetWeakPtr(), FormGlobalId(), field_id);
  controller_.NotifyShown(second_session_id);

  task_environment_.FastForwardBy(base::Milliseconds(100));
  EXPECT_CALL(other_delegate, DidAcceptSuggestion(_, _, _, _)).Times(0);
  EXPECT_FALSE(controller_.AcceptSuggestion(
      0, AutofillMetrics::SuggestionAcceptedMethod::kTap));

  task_environment_.FastForwardBy(base::Milliseconds(400));
  EXPECT_CALL(other_delegate, DidAcceptSuggestion(_, _, _, field_id));
  EXPECT_TRUE(controller_.AcceptSuggestion(
      0, AutofillMetrics::SuggestionAcceptedMethod::kTap));
  testing::Mock::VerifyAndClearExpectations(&mock_delegate_);
  testing::Mock::VerifyAndClearExpectations(&other_delegate);
}

// Tests that `UpdateSuggestions()` with empty suggestions hides the showing
// suggestions.
TEST_F(AutofillSuggestionControllerIOSTest,
       UpdateSuggestionsWithoutSuggestionsHides) {
  controller_.Show(CreateTestSuggestions(),
                   AutofillSuggestionTriggerSource::kFormControlElementClicked,
                   mock_delegate_.GetWeakPtr(), test_form_id(),
                   test_field_id());

  EXPECT_CALL(mock_delegate_,
              OnSuggestionsHidden(SuggestionHidingReason::kNoSuggestions));
  controller_.UpdateSuggestions(
      {}, FillingProduct::kAddress,
      AutofillSuggestionTriggerSource::kFormControlElementClicked);

  EXPECT_FALSE(controller_.is_showing());
  EXPECT_EQ(controller_.GetUiSessionId(), std::nullopt);
}

// Tests that `UpdateSuggestions()` hides with `kStaleData` on product mismatch.
TEST_F(AutofillSuggestionControllerIOSTest,
       UpdateSuggestionsProductMismatchHidesAsStale) {
  EXPECT_CALL(mock_delegate_, GetMainFillingProduct())
      .WillRepeatedly(Return(FillingProduct::kAddress));
  controller_.Show(CreateTestSuggestions(),
                   AutofillSuggestionTriggerSource::kFormControlElementClicked,
                   mock_delegate_.GetWeakPtr(), test_form_id(),
                   test_field_id());

  EXPECT_CALL(mock_delegate_, OnSuggestionsShown).Times(0);
  EXPECT_CALL(mock_delegate_,
              OnSuggestionsHidden(SuggestionHidingReason::kStaleData));
  controller_.UpdateSuggestions(
      {Suggestion(u"Card", SuggestionType::kCreditCardEntry)},
      FillingProduct::kCreditCard,
      AutofillSuggestionTriggerSource::kFormControlElementClicked);

  EXPECT_FALSE(controller_.is_showing());
  EXPECT_EQ(controller_.GetUiSessionId(), std::nullopt);
}

// Tests that `UpdateSuggestions()` notifies the delegate of the updated
// suggestions while keeping the same session.
TEST_F(AutofillSuggestionControllerIOSTest, UpdateSuggestionsNotifiesDelegate) {
  controller_.Show(CreateTestSuggestions(),
                   AutofillSuggestionTriggerSource::kFormControlElementClicked,
                   mock_delegate_.GetWeakPtr(), test_form_id(),
                   test_field_id());
  const std::optional<AutofillSuggestionControllerIOS::UiSessionId> session_id =
      controller_.GetUiSessionId();

  std::vector<Suggestion> updated_suggestions = {
      Suggestion(u"Jane Doe", SuggestionType::kAddressEntry)};
  EXPECT_CALL(
      mock_delegate_,
      OnSuggestionsShown(
          ElementsAre(Field(&Suggestion::main_text,
                            Field(&Suggestion::Text::value, u"Jane Doe"))),
          _));
  controller_.UpdateSuggestions(
      updated_suggestions, FillingProduct::kAddress,
      AutofillSuggestionTriggerSource::kFormControlElementClicked);

  EXPECT_TRUE(controller_.is_showing());
  EXPECT_EQ(controller_.GetUiSessionId(), session_id);
}

// Tests that `UpdateSuggestions()` resets the 500ms tapjacking lockout.
TEST_F(AutofillSuggestionControllerIOSTest,
       UpdateSuggestionsResetsAcceptanceThreshold) {
  controller_.Show(CreateTestSuggestions(),
                   AutofillSuggestionTriggerSource::kFormControlElementClicked,
                   mock_delegate_.GetWeakPtr(), test_form_id(),
                   test_field_id());
  controller_.NotifyShown(*controller_.GetUiSessionId());
  task_environment_.FastForwardBy(base::Milliseconds(500));

  controller_.UpdateSuggestions(
      {Suggestion(u"Other User", SuggestionType::kAddressEntry)},
      FillingProduct::kAddress,
      AutofillSuggestionTriggerSource::kFormControlElementClicked);
  controller_.NotifyShown(*controller_.GetUiSessionId());

  EXPECT_CALL(mock_delegate_, DidAcceptSuggestion(_, _, _, _)).Times(0);
  EXPECT_FALSE(controller_.AcceptSuggestion(
      0, AutofillMetrics::SuggestionAcceptedMethod::kTap));

  task_environment_.FastForwardBy(base::Milliseconds(499));
  EXPECT_FALSE(controller_.AcceptSuggestion(
      0, AutofillMetrics::SuggestionAcceptedMethod::kTap));

  task_environment_.FastForwardBy(base::Milliseconds(1));
  EXPECT_CALL(mock_delegate_, DidAcceptSuggestion(_, _, _, test_field_id()));
  EXPECT_TRUE(controller_.AcceptSuggestion(
      0, AutofillMetrics::SuggestionAcceptedMethod::kTap));
}

// Tests that `NotifyShown()` ignores a mismatched `session_id`.
TEST_F(AutofillSuggestionControllerIOSTest,
       NotifyShownIgnoresMismatchedSessionId) {
  const auto session_id = controller_.Show(
      CreateTestSuggestions(),
      AutofillSuggestionTriggerSource::kFormControlElementClicked,
      mock_delegate_.GetWeakPtr(), test_form_id(), test_field_id());
  const auto wrong_session_id = GenerateSuggestionUiSessionId();
  ASSERT_NE(wrong_session_id, session_id);

  task_environment_.FastForwardBy(base::Milliseconds(600));
  controller_.NotifyShown(wrong_session_id);

  EXPECT_CALL(mock_delegate_, DidAcceptSuggestion(_, _, _, _)).Times(0);
  EXPECT_FALSE(controller_.AcceptSuggestion(
      0, AutofillMetrics::SuggestionAcceptedMethod::kTap));
  testing::Mock::VerifyAndClearExpectations(&mock_delegate_);

  controller_.NotifyShown(session_id);
  EXPECT_CALL(mock_delegate_, DidAcceptSuggestion(_, _, _, _)).Times(0);
  EXPECT_FALSE(controller_.AcceptSuggestion(
      0, AutofillMetrics::SuggestionAcceptedMethod::kTap));
  testing::Mock::VerifyAndClearExpectations(&mock_delegate_);

  task_environment_.FastForwardBy(base::Milliseconds(500));
  EXPECT_CALL(mock_delegate_, DidAcceptSuggestion(_, _, _, test_field_id()));
  EXPECT_TRUE(controller_.AcceptSuggestion(
      0, AutofillMetrics::SuggestionAcceptedMethod::kTap));
}

// Tests that `NotifyShown()` starts the lockout on first render.
TEST_F(AutofillSuggestionControllerIOSTest,
       NotifyShownRestartsAcceptanceThreshold) {
  const auto session_id = controller_.Show(
      CreateTestSuggestions(),
      AutofillSuggestionTriggerSource::kFormControlElementClicked,
      mock_delegate_.GetWeakPtr(), FormGlobalId(),
      MainFrameFieldId(FieldRendererId(1)));

  task_environment_.FastForwardBy(base::Milliseconds(600));
  controller_.NotifyShown(session_id);

  task_environment_.FastForwardBy(base::Milliseconds(100));
  EXPECT_FALSE(controller_.AcceptSuggestion(
      0, AutofillMetrics::SuggestionAcceptedMethod::kTap));

  task_environment_.FastForwardBy(base::Milliseconds(400));
  EXPECT_TRUE(controller_.AcceptSuggestion(
      0, AutofillMetrics::SuggestionAcceptedMethod::kTap));
}

// Tests that `OnSurfaceHidden()` re-arms the `NotifyShown()` timer.
TEST_F(AutofillSuggestionControllerIOSTest,
       OnSurfaceHiddenRestartsAcceptanceThreshold) {
  const auto session_id = controller_.Show(
      CreateTestSuggestions(),
      AutofillSuggestionTriggerSource::kFormControlElementClicked,
      mock_delegate_.GetWeakPtr(), FormGlobalId(),
      MainFrameFieldId(FieldRendererId(1)));
  controller_.NotifyShown(session_id);
  task_environment_.FastForwardBy(base::Milliseconds(600));

  controller_.OnSurfaceHidden();
  task_environment_.FastForwardBy(base::Milliseconds(600));
  controller_.NotifyShown(session_id);

  task_environment_.FastForwardBy(base::Milliseconds(100));
  EXPECT_FALSE(controller_.AcceptSuggestion(
      0, AutofillMetrics::SuggestionAcceptedMethod::kTap));

  task_environment_.FastForwardBy(base::Milliseconds(400));
  EXPECT_TRUE(controller_.AcceptSuggestion(
      0, AutofillMetrics::SuggestionAcceptedMethod::kTap));
}

// Tests that `AcceptSuggestion()` is blocked before `NotifyShown()`, even when
// the threshold is disabled for testing.
TEST_F(AutofillSuggestionControllerIOSTest,
       AcceptSuggestionIgnoredBeforeNotifyShown) {
  controller_.SetDisableThresholdForTesting(true);
  controller_.Show(CreateTestSuggestions(),
                   AutofillSuggestionTriggerSource::kFormControlElementClicked,
                   mock_delegate_.GetWeakPtr(), test_form_id(),
                   test_field_id());
  task_environment_.FastForwardBy(base::Seconds(1));

  EXPECT_CALL(mock_delegate_, DidAcceptSuggestion(_, _, _, _)).Times(0);
  EXPECT_FALSE(controller_.AcceptSuggestion(
      0, AutofillMetrics::SuggestionAcceptedMethod::kTap));
}

// Tests that `OnSurfaceHidden()` blocks acceptance until `NotifyShown()` runs
// again and the threshold elapses.
TEST_F(AutofillSuggestionControllerIOSTest,
       AcceptSuggestionIgnoredAfterOnSurfaceHidden) {
  const auto session_id = controller_.Show(
      CreateTestSuggestions(),
      AutofillSuggestionTriggerSource::kFormControlElementClicked,
      mock_delegate_.GetWeakPtr(), test_form_id(), test_field_id());
  controller_.NotifyShown(session_id);
  task_environment_.FastForwardBy(base::Seconds(1));

  controller_.OnSurfaceHidden();
  EXPECT_CALL(mock_delegate_, DidAcceptSuggestion(_, _, _, _)).Times(0);
  EXPECT_FALSE(controller_.AcceptSuggestion(
      0, AutofillMetrics::SuggestionAcceptedMethod::kTap));

  controller_.NotifyShown(session_id);
  task_environment_.FastForwardBy(base::Milliseconds(499));
  EXPECT_FALSE(controller_.AcceptSuggestion(
      0, AutofillMetrics::SuggestionAcceptedMethod::kTap));

  task_environment_.FastForwardBy(base::Milliseconds(1));
  EXPECT_CALL(mock_delegate_, DidAcceptSuggestion(_, _, _, test_field_id()));
  EXPECT_TRUE(controller_.AcceptSuggestion(
      0, AutofillMetrics::SuggestionAcceptedMethod::kTap));
}

// Tests that `UpdateSuggestions()` clears rendered state until `NotifyShown()`
// runs and the threshold elapses.
TEST_F(AutofillSuggestionControllerIOSTest,
       UpdateSuggestionsClearsRenderedStateUntilNotifyShown) {
  const auto session_id = controller_.Show(
      CreateTestSuggestions(),
      AutofillSuggestionTriggerSource::kFormControlElementClicked,
      mock_delegate_.GetWeakPtr(), test_form_id(), test_field_id());
  controller_.NotifyShown(session_id);
  task_environment_.FastForwardBy(base::Seconds(1));

  controller_.UpdateSuggestions(
      {Suggestion(u"Other User", SuggestionType::kAddressEntry)},
      FillingProduct::kAddress,
      AutofillSuggestionTriggerSource::kFormControlElementClicked);
  task_environment_.FastForwardBy(base::Seconds(1));

  EXPECT_CALL(mock_delegate_, DidAcceptSuggestion(_, _, _, _)).Times(0);
  EXPECT_FALSE(controller_.AcceptSuggestion(
      0, AutofillMetrics::SuggestionAcceptedMethod::kTap));

  controller_.NotifyShown(session_id);
  task_environment_.FastForwardBy(base::Milliseconds(499));
  EXPECT_FALSE(controller_.AcceptSuggestion(
      0, AutofillMetrics::SuggestionAcceptedMethod::kTap));

  task_environment_.FastForwardBy(base::Milliseconds(1));
  EXPECT_CALL(mock_delegate_, DidAcceptSuggestion(_, _, _, test_field_id()));
  EXPECT_TRUE(controller_.AcceptSuggestion(
      0, AutofillMetrics::SuggestionAcceptedMethod::kTap));
}

// Tests that showing suggestions for another field closes the session of the
// showing suggestions on its delegate before starting the new one.
TEST_F(AutofillSuggestionControllerIOSTest,
       ShowForAnotherFieldClosesPreviousSession) {
  const FieldGlobalId first_field_id = MainFrameFieldId(FieldRendererId(1));
  controller_.Show(CreateTestSuggestions(),
                   AutofillSuggestionTriggerSource::kFormControlElementClicked,
                   mock_delegate_.GetWeakPtr(), FormGlobalId(), first_field_id);

  {
    InSequence s;
    EXPECT_CALL(mock_delegate_,
                OnSuggestionsHidden(SuggestionHidingReason::kViewDestroyed));
    EXPECT_CALL(mock_delegate_, OnSuggestionsShown(_, _));
  }
  const FieldGlobalId other_field_id = MainFrameFieldId(FieldRendererId(2));
  controller_.Show(CreateTestSuggestions(),
                   AutofillSuggestionTriggerSource::kFormControlElementClicked,
                   mock_delegate_.GetWeakPtr(), FormGlobalId(), other_field_id);

  EXPECT_TRUE(controller_.is_showing());
  EXPECT_EQ(controller_.field_id(), other_field_id);
  // The controller hides the showing suggestions on destruction.
  testing::Mock::VerifyAndClearExpectations(&mock_delegate_);
}

// Tests that `IsShowingForFrame()` matches both the field's frame and its
// form's frame.
TEST_F(AutofillSuggestionControllerIOSTest, IsShowingForFrame) {
  const LocalFrameToken main_frame_token(
      *DeserializeJavaScriptFrameId(web::kMainFakeFrameId));
  const LocalFrameToken child_frame_token(
      *DeserializeJavaScriptFrameId(web::kChildFakeFrameId));
  const LocalFrameToken other_child_frame_token(
      *DeserializeJavaScriptFrameId(web::kChildFakeFrameId2));
  EXPECT_FALSE(controller_.IsShowingForFrame(main_frame_token));
  EXPECT_FALSE(controller_.IsShowingForFrame(LocalFrameToken()));

  controller_.Show(CreateTestSuggestions(),
                   AutofillSuggestionTriggerSource::kFormControlElementClicked,
                   mock_delegate_.GetWeakPtr(), FormGlobalId(),
                   MainFrameFieldId(FieldRendererId(1)));

  EXPECT_TRUE(controller_.IsShowingForFrame(main_frame_token));
  EXPECT_FALSE(controller_.IsShowingForFrame(child_frame_token));
  EXPECT_FALSE(controller_.IsShowingForFrame(LocalFrameToken()));

  controller_.Hide(SuggestionHidingReason::kUserAborted);
  EXPECT_FALSE(controller_.IsShowingForFrame(main_frame_token));

  // A field in a child frame whose form is hosted by the main frame matches
  // both frames, and no other frame.
  controller_.Show(CreateTestSuggestions(),
                   AutofillSuggestionTriggerSource::kFormControlElementClicked,
                   mock_delegate_.GetWeakPtr(),
                   FormGlobalId(main_frame_token, FormRendererId(1)),
                   FieldGlobalId(child_frame_token, FieldRendererId(1)));

  EXPECT_TRUE(controller_.IsShowingForFrame(main_frame_token));
  EXPECT_TRUE(controller_.IsShowingForFrame(child_frame_token));
  EXPECT_FALSE(controller_.IsShowingForFrame(other_child_frame_token));
  EXPECT_FALSE(controller_.IsShowingForFrame(LocalFrameToken()));
}

// Tests that the observer bridge forwards events and unregisters safely in
// either teardown order.
TEST_F(AutofillSuggestionControllerIOSTest,
       ObserverBridgeForwardsEventsAndUnregistersOnDestruction) {
  FakeSuggestionControllerObserver* observer =
      [[FakeSuggestionControllerObserver alloc] init];
  auto bridge = std::make_unique<AutofillSuggestionControllerObserverBridge>(
      observer, &controller_);

  controller_.Show(CreateTestSuggestions(),
                   AutofillSuggestionTriggerSource::kFormControlElementClicked,
                   mock_delegate_.GetWeakPtr(), test_form_id(),
                   test_field_id());
  EXPECT_EQ(observer.changeCount, 1);
  EXPECT_EQ(observer.lastController, &controller_);

  observer.lastController = nullptr;
  controller_.UpdateSuggestions(
      CreateTestSuggestions(), FillingProduct::kAddress,
      AutofillSuggestionTriggerSource::kFormControlElementClicked);
  EXPECT_EQ(observer.changeCount, 2);
  EXPECT_EQ(observer.lastController, &controller_);

  observer.lastController = nullptr;
  controller_.Hide(SuggestionHidingReason::kUserAborted);
  EXPECT_EQ(observer.changeCount, 3);
  EXPECT_EQ(observer.lastController, &controller_);

  // Destroying the bridge before the controller unregisters the observer.
  bridge.reset();
  controller_.Show(CreateTestSuggestions(),
                   AutofillSuggestionTriggerSource::kFormControlElementClicked,
                   mock_delegate_.GetWeakPtr(), test_form_id(),
                   test_field_id());
  EXPECT_EQ(observer.changeCount, 3);

  // Destroying the controller before the bridge does not crash.
  auto local_controller = std::make_unique<AutofillSuggestionControllerIOS>();
  auto local_bridge =
      std::make_unique<AutofillSuggestionControllerObserverBridge>(
          observer, local_controller.get());
  local_controller->Show(
      CreateTestSuggestions(),
      AutofillSuggestionTriggerSource::kFormControlElementClicked,
      mock_delegate_.GetWeakPtr(), test_form_id(), test_field_id());
  EXPECT_EQ(observer.changeCount, 4);
  EXPECT_EQ(observer.lastController, local_controller.get());

  // Hide before resetting `local_controller` so its destructor does not
  // re-populate `observer.lastController` via `local_bridge`.
  local_controller->Hide(SuggestionHidingReason::kUserAborted);
  observer.lastController = nullptr;
  local_controller.reset();
  local_bridge.reset();
}

// Tests `CanAcceptSuggestion()` across bounds, tapjacking lockout,
// acceptability, hidden state, and dead delegate conditions.
TEST_F(AutofillSuggestionControllerIOSTest,
       CanAcceptSuggestionChecksPreconditions) {
  EXPECT_FALSE(controller_.CanAcceptSuggestion(0));

  std::vector<Suggestion> suggestions = CreateTestSuggestions();
  Suggestion loading_suggestion(u"Loading", SuggestionType::kAddressEntry);
  loading_suggestion.acceptability =
      Suggestion::Acceptability::kUnselectableAndUnacceptable;
  suggestions.push_back(std::move(loading_suggestion));

  auto local_delegate =
      std::make_unique<NiceMock<MockAutofillSuggestionDelegate>>();
  ON_CALL(*local_delegate, GetMainFillingProduct())
      .WillByDefault(Return(FillingProduct::kAddress));
  const auto session_id = controller_.Show(
      std::move(suggestions),
      AutofillSuggestionTriggerSource::kFormControlElementClicked,
      local_delegate->GetWeakPtr(), test_form_id(), test_field_id());

  // Blocked before `NotifyShown()`.
  EXPECT_FALSE(controller_.CanAcceptSuggestion(0));

  controller_.NotifyShown(session_id);
  // Blocked during the 500ms tapjacking threshold.
  EXPECT_FALSE(controller_.CanAcceptSuggestion(0));
  task_environment_.FastForwardBy(base::Milliseconds(499));
  EXPECT_FALSE(controller_.CanAcceptSuggestion(0));

  // Allowed once the threshold elapses, only for valid acceptable indices.
  task_environment_.FastForwardBy(base::Milliseconds(1));
  EXPECT_TRUE(controller_.CanAcceptSuggestion(0));
  EXPECT_TRUE(controller_.CanAcceptSuggestion(1));
  EXPECT_FALSE(controller_.CanAcceptSuggestion(-1));
  EXPECT_FALSE(controller_.CanAcceptSuggestion(3));
  EXPECT_FALSE(controller_.CanAcceptSuggestion(2));

  // Blocked when the surface is hidden until `NotifyShown()` runs again.
  controller_.OnSurfaceHidden();
  EXPECT_FALSE(controller_.CanAcceptSuggestion(0));
  controller_.NotifyShown(session_id);
  task_environment_.FastForwardBy(base::Milliseconds(500));
  EXPECT_TRUE(controller_.CanAcceptSuggestion(0));

  // Blocked when the delegate is destroyed.
  local_delegate.reset();
  EXPECT_FALSE(controller_.CanAcceptSuggestion(0));

  // Blocked when the controller is hidden.
  controller_.Hide(SuggestionHidingReason::kUserAborted);
  EXPECT_FALSE(controller_.CanAcceptSuggestion(0));
}

// Observer that synchronously hides `controller` during `OnSuggestionsShown`.
class ReentrantHideObserver : public AutofillSuggestionControllerIOS::Observer {
 public:
  void OnSuggestionsShown(
      AutofillSuggestionControllerIOS* controller) override {
    ++shown_count;
    controller->Hide(SuggestionHidingReason::kEndEditing);
  }
  void OnSuggestionsHidden(AutofillSuggestionControllerIOS* controller,
                           SuggestionHidingReason reason) override {
    ++hidden_count;
  }
  int shown_count = 0;
  int hidden_count = 0;
};

// Tests that an observer calling `Hide()` during `OnSuggestionsShown()` is safe
// and skips notifying subsequent observers.
TEST_F(AutofillSuggestionControllerIOSTest,
       HideInsideOnSuggestionsShownObserverIsSafe) {
  ReentrantHideObserver hiding_observer;
  NiceMock<MockObserver> second_observer;
  EXPECT_CALL(second_observer, OnSuggestionsShown).Times(0);

  controller_.AddObserver(&hiding_observer);
  controller_.AddObserver(&second_observer);
  controller_.Show(CreateTestSuggestions(),
                   AutofillSuggestionTriggerSource::kFormControlElementClicked,
                   mock_delegate_.GetWeakPtr(), test_form_id(),
                   test_field_id());

  EXPECT_FALSE(controller_.is_showing());
  EXPECT_EQ(hiding_observer.shown_count, 1);
  EXPECT_EQ(hiding_observer.hidden_count, 1);

  controller_.RemoveObserver(&second_observer);
  controller_.RemoveObserver(&hiding_observer);
}

}  // namespace
}  // namespace autofill
