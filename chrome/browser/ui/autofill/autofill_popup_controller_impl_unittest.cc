// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/autofill/autofill_popup_controller_impl.h"

#include <optional>
#include <utility>

#include "base/i18n/rtl.h"
#include "base/memory/weak_ptr.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/ui/autofill/autofill_popup_controller.h"
#include "chrome/browser/ui/autofill/autofill_popup_controller_impl_test_api.h"
#include "chrome/browser/ui/autofill/autofill_suggestion_controller.h"
#include "chrome/browser/ui/autofill/autofill_suggestion_controller_test_base.h"
#include "chrome/browser/ui/autofill/popup_controller_common.h"
#include "chrome/browser/ui/autofill/test_autofill_popup_controller_autofill_client.h"
#include "components/autofill/core/browser/country_type.h"
#include "components/autofill/core/browser/filling/filling_product.h"
#include "components/autofill/core/browser/foundations/browser_autofill_manager_test_api.h"
#include "components/autofill/core/browser/payments/constants.h"
#include "components/autofill/core/browser/suggestions/suggestion.h"
#include "components/autofill/core/browser/suggestions/suggestion_hiding_reason.h"
#include "components/autofill/core/browser/suggestions/suggestion_type.h"
#include "components/autofill/core/browser/ui/popup_interaction.h"
#include "components/autofill/core/browser/ui/popup_open_enums.h"
#include "components/autofill/core/browser/webdata/autocomplete/autocomplete_table_label_sensitive.h"
#include "components/autofill/core/common/aliases.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/autofill/core/common/unique_ids.h"
#include "content/public/browser/weak_document_ptr.h"
#include "content/public/test/mock_navigation_handle.h"
#include "content/public/test/mock_render_process_host.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/test_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/accessibility/ax_node.h"
#include "ui/accessibility/ax_tree_id.h"
#include "ui/accessibility/ax_tree_manager.h"
#include "ui/accessibility/ax_tree_manager_map.h"
#include "ui/accessibility/platform/ax_platform.h"
#include "ui/accessibility/platform/ax_platform_node_base.h"
#include "ui/accessibility/platform/ax_platform_node_delegate.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/native_ui_types.h"
#include "ui/gfx/range/range.h"

#if !BUILDFLAG(IS_CHROMEOS)
#include "content/public/test/scoped_accessibility_mode_override.h"
#endif  // !BUILDFLAG(IS_CHROMEOS)
namespace autofill {
namespace {

using ::testing::_;
using ::testing::AllOf;
using ::testing::ElementsAre;
using ::testing::Eq;
using ::testing::Field;
using ::testing::InSequence;
using ::testing::IsEmpty;
using ::testing::Matcher;
using ::testing::Mock;
using ::testing::MockFunction;
using ::testing::Ne;
using ::testing::NiceMock;
using ::testing::Not;
using ::testing::Return;

Matcher<const AutofillSuggestionDelegate::SuggestionMetadata&>
EqualsSuggestionMetadata(
    AutofillSuggestionDelegate::SuggestionMetadata metadata) {
  return AllOf(
      Field(&AutofillSuggestionDelegate::SuggestionMetadata::multi_index,
            metadata.multi_index),
      Field(&AutofillSuggestionDelegate::SuggestionMetadata::from_search_result,
            metadata.from_search_result),
      Field(&AutofillSuggestionDelegate::SuggestionMetadata::was_obscured,
            metadata.was_obscured));
}

// Simulates the popup's delegate going away while the popup is still alive.
void DestroyDelegate(BrowserAutofillManagerForPopupTest& manager) {
  test_api(manager).SetExternalDelegate(nullptr);
}

class TestSubPopupController : public AutofillPopupControllerImpl {
 public:
  TestSubPopupController(base::WeakPtr<AutofillSuggestionDelegate> delegate,
                         content::WebContents* web_contents,
                         PopupControllerCommon controller_common,
                         base::WeakPtr<AutofillPopupControllerImpl> parent)
      : AutofillPopupControllerImpl(std::move(delegate),
                                    web_contents,
                                    std::move(controller_common),
                                    std::move(parent)) {}
  ~TestSubPopupController() override = default;

  MOCK_METHOD(void, Hide, (SuggestionHidingReason reason), (override));
  MOCK_METHOD(gfx::NativeView, container_view, (), (const, override));

  void DoHide(SuggestionHidingReason reason) {
    AutofillPopupControllerImpl::Hide(reason);
  }
};

using AutofillPopupControllerImplTest = AutofillSuggestionControllerTestBase<
    TestAutofillPopupControllerAutofillClient<>>;

TEST_F(AutofillPopupControllerImplTest, AcceptSuggestionRespectsTimeout) {
  // Calls before the threshold are ignored.
  MockFunction<void()> check;
  {
    InSequence s;
    EXPECT_CALL(check, Call);
    EXPECT_CALL(manager().external_delegate(), DidAcceptSuggestion);
  }

  ShowSuggestions(manager(), {SuggestionType::kAddressEntry});
  client().suggestion_controller(manager()).OnPopupPainted();
  client().suggestion_controller(manager()).AcceptSuggestion(
      /*index=*/0, AutofillMetrics::SuggestionAcceptedMethod::kMouse,
      /*was_obscured=*/false);
  task_environment()->FastForwardBy(base::Milliseconds(100));
  client().suggestion_controller(manager()).AcceptSuggestion(
      /*index=*/0, AutofillMetrics::SuggestionAcceptedMethod::kMouse,
      /*was_obscured=*/false);
  task_environment()->FastForwardBy(base::Milliseconds(400));

  // Only now suggestions should be accepted.
  check.Call();
  client().suggestion_controller(manager()).AcceptSuggestion(
      /*index=*/0, AutofillMetrics::SuggestionAcceptedMethod::kMouse,
      /*was_obscured=*/false);
}

// Tests that the time threshold for accepting suggestions only starts counting
// once the view is painted.
TEST_F(AutofillPopupControllerImplTest, AcceptSuggestionRespectsWaitsForPaint) {
  // Calls before the threshold are ignored.
  MockFunction<void()> check;
  {
    InSequence s;
    EXPECT_CALL(check, Call);
    EXPECT_CALL(manager().external_delegate(), DidAcceptSuggestion);
  }

  ShowSuggestions(manager(), {SuggestionType::kAddressEntry});

  // No matter how long painting takes, the threshold starts counting only once
  // the popup has been painted.
  task_environment()->FastForwardBy(base::Seconds(2));
  client().suggestion_controller(manager()).AcceptSuggestion(
      /*index=*/0, AutofillMetrics::SuggestionAcceptedMethod::kMouse,
      /*was_obscured=*/false);

  client().suggestion_controller(manager()).OnPopupPainted();
  client().suggestion_controller(manager()).AcceptSuggestion(
      /*index=*/0, AutofillMetrics::SuggestionAcceptedMethod::kMouse,
      /*was_obscured=*/false);
  task_environment()->FastForwardBy(base::Milliseconds(500));

  // Only now suggestions should be accepted.
  check.Call();
  client().suggestion_controller(manager()).AcceptSuggestion(
      /*index=*/0, AutofillMetrics::SuggestionAcceptedMethod::kMouse,
      /*was_obscured=*/false);
}

// Tests that reshowing the suggestions resets the accept threshold.
TEST_F(AutofillPopupControllerImplTest,
       AcceptSuggestionTimeoutIsUpdatedOnPopupUpdate) {
  // Calls before the threshold are ignored.
  MockFunction<void()> check;
  {
    InSequence s;
    EXPECT_CALL(check, Call);
    EXPECT_CALL(manager().external_delegate(), DidAcceptSuggestion);
  }

  ShowSuggestions(manager(), {SuggestionType::kAddressEntry});

  client().suggestion_controller(manager()).OnPopupPainted();
  // Calls before the threshold are ignored.
  client().suggestion_controller(manager()).AcceptSuggestion(
      /*index=*/0, AutofillMetrics::SuggestionAcceptedMethod::kMouse,
      /*was_obscured=*/false);
  task_environment()->FastForwardBy(base::Milliseconds(100));
  client().suggestion_controller(manager()).AcceptSuggestion(
      /*index=*/0, AutofillMetrics::SuggestionAcceptedMethod::kMouse,
      /*was_obscured=*/false);
  task_environment()->FastForwardBy(base::Milliseconds(400));

  // Show the suggestions again (simulating, e.g., a click somewhere slightly
  // different).
  ShowSuggestions(manager(), {SuggestionType::kAddressEntry});

  // The threshold timer does not start until the popup is painted.
  task_environment()->FastForwardBy(base::Seconds(2));
  client().suggestion_controller(manager()).AcceptSuggestion(
      /*index=*/0, AutofillMetrics::SuggestionAcceptedMethod::kMouse,
      /*was_obscured=*/false);
  client().suggestion_controller(manager()).OnPopupPainted();

  // After waiting again, suggestions become acceptable.
  client().suggestion_controller(manager()).AcceptSuggestion(
      /*index=*/0, AutofillMetrics::SuggestionAcceptedMethod::kMouse,
      /*was_obscured=*/false);
  task_environment()->FastForwardBy(base::Milliseconds(500));
  check.Call();
  client().suggestion_controller(manager()).AcceptSuggestion(
      /*index=*/0, AutofillMetrics::SuggestionAcceptedMethod::kMouse,
      /*was_obscured=*/false);
}

// Tests that updating datalist values resets the accept threshold.
TEST_F(AutofillPopupControllerImplTest,
       AcceptSuggestionTimeoutIsUpdatedOnDataListUpdate) {
  base::test::ScopedFeatureList scoped_feature_list{
      features::kAutofillResetAcceptanceBarrierOnDataListUpdate};
  MockFunction<void()> check;
  {
    InSequence s;
    EXPECT_CALL(check, Call);
    EXPECT_CALL(manager().external_delegate(), DidAcceptSuggestion);
  }

  ShowSuggestions(manager(), {SuggestionType::kDatalistEntry,
                              SuggestionType::kAddressEntry});
  client().suggestion_controller(manager()).OnPopupPainted();
  task_environment()->FastForwardBy(base::Milliseconds(500));

  // Mutating the datalist shifts the address entry to index 0 and must reset
  // the acceptance barrier until the popup is painted and 500ms elapse.
  client().suggestion_controller(manager()).UpdateDataListValues({});
  client().suggestion_controller(manager()).AcceptSuggestion(
      /*index=*/0, AutofillMetrics::SuggestionAcceptedMethod::kMouse,
      /*was_obscured=*/false);
  client().suggestion_controller(manager()).OnPopupPainted();
  client().suggestion_controller(manager()).AcceptSuggestion(
      /*index=*/0, AutofillMetrics::SuggestionAcceptedMethod::kMouse,
      /*was_obscured=*/false);

  // After waiting 500ms again, suggestions become acceptable.
  task_environment()->FastForwardBy(base::Milliseconds(500));
  check.Call();
  client().suggestion_controller(manager()).AcceptSuggestion(
      /*index=*/0, AutofillMetrics::SuggestionAcceptedMethod::kMouse,
      /*was_obscured=*/false);
}

TEST_F(AutofillPopupControllerImplTest, SubPopupIsCreatedWithViewFromParent) {
  base::WeakPtr<AutofillSuggestionController> sub_controller =
      client().suggestion_controller(manager()).OpenSubPopup(
          {0, 0, 10, 10}, {}, AutoselectFirstSuggestion(false));
  EXPECT_TRUE(sub_controller);
}

// Tests that a sub-popup shares its UI session id with its parent controller.
TEST_F(AutofillPopupControllerImplTest, SubPopupHasSameUiSessionIdAsParent) {
  const std::optional<AutofillSuggestionController::UiSessionId> parent_id =
      client().suggestion_controller(manager()).GetUiSessionId();
  ASSERT_TRUE(parent_id.has_value());
  base::WeakPtr<AutofillSuggestionController> sub_controller =
      client().suggestion_controller(manager()).OpenSubPopup(
          {0, 0, 10, 10}, {}, AutoselectFirstSuggestion(false));
  EXPECT_TRUE(sub_controller);
  EXPECT_EQ(sub_controller->GetUiSessionId(), parent_id);
}

TEST_F(AutofillPopupControllerImplTest,
       PopupInteraction_SubPopupMetricsAreLogged) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;
  ON_CALL(*client().sub_popup_view(), Show).WillByDefault(Return(true));

  base::WeakPtr<AutofillSuggestionController> sub_controller =
      client().suggestion_controller(manager()).OpenSubPopup(
          {0, 0, 10, 10},
          {Suggestion(SuggestionType::kUndo),
           Suggestion(SuggestionType::kAddressEntry)},
          AutoselectFirstSuggestion(false));
  ASSERT_TRUE(sub_controller);
  static_cast<AutofillPopupController&>(*sub_controller).OnPopupPainted();
  histogram_tester.ExpectBucketCount(
      "Autofill.PopupInteraction.PopupLevel.1.Address",
      PopupInteraction::kPopupShown, 1);
  histogram_tester.ExpectTotalCount(
      "Autofill.PopupInteraction.PopupLevel.1.Address", 1);
  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "Autofill_PopupInteraction_PopupLevel_1_SuggestionShown"));

  static_cast<AutofillPopupController&>(*sub_controller)
      .SelectSuggestion(/*index=*/0);
  histogram_tester.ExpectBucketCount(
      "Autofill.PopupInteraction.PopupLevel.1.Address",
      PopupInteraction::kSuggestionSelected, 1);
  histogram_tester.ExpectTotalCount(
      "Autofill.PopupInteraction.PopupLevel.1.Address", 2);
  EXPECT_EQ(1,
            user_action_tester.GetActionCount(
                "Autofill_PopupInteraction_PopupLevel_1_SuggestionSelected"));

  task_environment()->FastForwardBy(base::Milliseconds(1000));
  sub_controller->AcceptSuggestion(
      /*index=*/0, AutofillMetrics::SuggestionAcceptedMethod::kMouse,
      /*was_obscured=*/false);

  histogram_tester.ExpectBucketCount(
      "Autofill.PopupInteraction.PopupLevel.1.Address",
      PopupInteraction::kSuggestionAccepted, 1);
  histogram_tester.ExpectTotalCount(
      "Autofill.PopupInteraction.PopupLevel.1.Address", 3);
  histogram_tester.ExpectTotalCount("Autofill.PopupInteraction.PopupLevel.1",
                                    3);
  EXPECT_EQ(1,
            user_action_tester.GetActionCount(
                "Autofill_PopupInteraction_PopupLevel_1_SuggestionAccepted"));
}

TEST_F(AutofillPopupControllerImplTest,
       PopupInteraction_NonAddressSuggestion_LogOnlyHistogramMetrics) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;
  ON_CALL(*client().popup_view(), Show).WillByDefault(Return(true));

  ShowSuggestions(manager(), {SuggestionType::kAutocompleteEntry});

  histogram_tester.ExpectBucketCount(
      "Autofill.PopupInteraction.PopupLevel.0.Autocomplete",
      PopupInteraction::kPopupShown, 1);
  EXPECT_EQ(0, user_action_tester.GetActionCount(
                   "Autofill_PopupInteraction_PopupLevel_0_SuggestionShown"));
}

TEST_F(
    AutofillPopupControllerImplTest,
    PopupInteraction_TriggerSourcesThatOpensThePopupIndirectly_SubPopupMetricsAreNotLogged) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;
  ON_CALL(*client().popup_view(), Show).WillByDefault(Return(true));

  auto assert_popup_interaction_metrics_are_empty = [&]() {
    histogram_tester.ExpectBucketCount(
        "Autofill.PopupInteraction.PopupLevel.0.Address",
        PopupInteraction::kPopupShown, 0);
    histogram_tester.ExpectTotalCount(
        "Autofill.PopupInteraction.PopupLevel.0.Address", 0);
    EXPECT_EQ(0, user_action_tester.GetActionCount(
                     "Autofill_PopupInteraction_PopupLevel_0_SuggestionShown"));
  };

  ShowSuggestions(manager(), {SuggestionType::kAddressEntry},
                  AutofillSuggestionTriggerSource::kTextFieldValueChanged);
  assert_popup_interaction_metrics_are_empty();

  ShowSuggestions(
      manager(), {SuggestionType::kAddressEntry},
      AutofillSuggestionTriggerSource::kComposeDelayedProactiveNudge);
  assert_popup_interaction_metrics_are_empty();
}

TEST_F(AutofillPopupControllerImplTest,
       PopupInteraction_RootPopupMetricsAreLogged) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;
  ON_CALL(*client().popup_view(), Show).WillByDefault(Return(true));

  ShowSuggestions(manager(), {SuggestionType::kAddressEntry});
  histogram_tester.ExpectBucketCount(
      "Autofill.PopupInteraction.PopupLevel.0.Address",
      PopupInteraction::kPopupShown, 1);
  histogram_tester.ExpectTotalCount(
      "Autofill.PopupInteraction.PopupLevel.0.Address", 1);
  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "Autofill_PopupInteraction_PopupLevel_0_SuggestionShown"));

  static_cast<AutofillPopupController&>(
      client().suggestion_controller(manager()))
      .SelectSuggestion(/*index=*/0);
  histogram_tester.ExpectBucketCount(
      "Autofill.PopupInteraction.PopupLevel.0.Address",
      PopupInteraction::kSuggestionSelected, 1);
  histogram_tester.ExpectTotalCount(
      "Autofill.PopupInteraction.PopupLevel.0.Address", 2);
  EXPECT_EQ(1,
            user_action_tester.GetActionCount(
                "Autofill_PopupInteraction_PopupLevel_0_SuggestionSelected"));

  client().suggestion_controller(manager()).OnPopupPainted();
  task_environment()->FastForwardBy(base::Milliseconds(1000));
  client().suggestion_controller(manager()).AcceptSuggestion(
      /*index=*/0, AutofillMetrics::SuggestionAcceptedMethod::kMouse,
      /*was_obscured=*/false);

  histogram_tester.ExpectBucketCount(
      "Autofill.PopupInteraction.PopupLevel.0.Address",
      PopupInteraction::kSuggestionAccepted, 1);
  histogram_tester.ExpectTotalCount(
      "Autofill.PopupInteraction.PopupLevel.0.Address", 3);
  histogram_tester.ExpectTotalCount("Autofill.PopupInteraction.PopupLevel.0",
                                    3);
  EXPECT_EQ(1,
            user_action_tester.GetActionCount(
                "Autofill_PopupInteraction_PopupLevel_0_SuggestionAccepted"));
}

// Tests that `OnSuggestionsHidden()` is only called when hiding the root popup.
TEST_F(AutofillPopupControllerImplTest,
       OnSuggestionsHiddenIsCalledOnlyByRootPopup) {
  ShowSuggestions(manager(), {SuggestionType::kAddressEntry});
  // `OnSuggestionsShown` is also called by sub-popups, but they pass non-empty
  // multi_index.
  EXPECT_CALL(
      manager().external_delegate(),
      OnSuggestionsShown(
          _,
          Field(&AutofillSuggestionDelegate::SuggestionUiMetadata::multi_index,
                Not(IsEmpty()))));
  ON_CALL(*client().sub_popup_view(), Show).WillByDefault(Return(true));
  base::WeakPtr<AutofillSuggestionController> sub_controller =
      client().suggestion_controller(manager()).OpenSubPopup(
          {0, 0, 10, 10}, {}, AutoselectFirstSuggestion(false));

  EXPECT_CALL(manager().external_delegate(), OnSuggestionsHidden).Times(0);
  sub_controller->Hide(SuggestionHidingReason::kUserAborted);

  EXPECT_CALL(manager().external_delegate(),
              OnSuggestionsHidden(SuggestionHidingReason::kUserAborted));
  client().suggestion_controller(manager()).Hide(
      SuggestionHidingReason::kUserAborted);
}

// Tests that the correct parent index is passed to the delegate for a level 1
// sub-popup.
TEST_F(AutofillPopupControllerImplTest,
       OnSuggestionsShownPassesCorrectIndicesForSubPopup_Level1) {
  // Set expectation on root view to return index 2 as the anchor.
  EXPECT_CALL(*client().popup_view(), GetIndexOfSubPopupAnchorSuggestion)
      .WillOnce(Return(2));

  EXPECT_CALL(
      manager().external_delegate(),
      OnSuggestionsShown(_, Eq(AutofillSuggestionDelegate::SuggestionUiMetadata(
                                {.multi_index = {2}}))));

  ON_CALL(*client().sub_popup_view(), Show).WillByDefault(Return(true));
  base::WeakPtr<AutofillSuggestionController> sub_controller =
      client().suggestion_controller(manager()).OpenSubPopup(
          {0, 0, 10, 10}, {}, AutoselectFirstSuggestion(false));
}

// Tests that the correct parent indices are recursively passed to the delegate
// for a level 2 sub-popup.
TEST_F(AutofillPopupControllerImplTest,
       OnSuggestionsShownPassesCorrectIndicesForSubPopup_Level2) {
  NiceMock<MockAutofillPopupView> sub2_popup_view;

  // Root view returns index 2 for sub1 anchor.
  EXPECT_CALL(*client().popup_view(), GetIndexOfSubPopupAnchorSuggestion)
      .WillRepeatedly(Return(2));

  // Sub1 view returns index 1 for sub2 anchor.
  EXPECT_CALL(*client().sub_popup_view(), GetIndexOfSubPopupAnchorSuggestion)
      .WillOnce(Return(1));

  // When sub1 opens sub2, it will call sub1_view->CreateSubPopupView.
  // We mock it to return sub2_popup_view.
  EXPECT_CALL(*client().sub_popup_view(), CreateSubPopupView)
      .WillOnce(Return(sub2_popup_view.GetWeakPtr()));

  {
    InSequence s;
    EXPECT_CALL(manager().external_delegate(),
                OnSuggestionsShown(
                    _, Eq(AutofillSuggestionDelegate::SuggestionUiMetadata(
                           {.multi_index = {2}}))));
    EXPECT_CALL(manager().external_delegate(),
                OnSuggestionsShown(
                    _, Eq(AutofillSuggestionDelegate::SuggestionUiMetadata(
                           {.multi_index = {2, 1}}))));
  }

  ON_CALL(*client().sub_popup_view(), Show).WillByDefault(Return(true));
  ON_CALL(sub2_popup_view, Show).WillByDefault(Return(true));

  base::WeakPtr<AutofillSuggestionController> sub1_controller =
      client().suggestion_controller(manager()).OpenSubPopup(
          {0, 0, 10, 10}, {}, AutoselectFirstSuggestion(false));

  base::WeakPtr<AutofillSuggestionController> sub2_controller =
      static_cast<AutofillPopupController*>(sub1_controller.get())
          ->OpenSubPopup({0, 0, 10, 10}, {}, AutoselectFirstSuggestion(false));
}

TEST_F(AutofillPopupControllerImplTest, EventsAreDelegatedToChildrenAndView) {
  EXPECT_CALL(manager().external_delegate(), OnSuggestionsShown).Times(0);
  base::WeakPtr<AutofillSuggestionController> sub_controller =
      client().suggestion_controller(manager()).OpenSubPopup(
          {0, 0, 10, 10}, {}, AutoselectFirstSuggestion(false));

  input::NativeWebKeyboardEvent event = CreateKeyPressEvent(ui::VKEY_LEFT);
  EXPECT_CALL(*client().sub_popup_view(), HandleKeyPressEvent)
      .WillOnce(Return(true));
  EXPECT_CALL(*client().popup_view(), HandleKeyPressEvent).Times(0);
  EXPECT_TRUE(
      client().suggestion_controller(manager()).HandleKeyPressEvent(event));

  EXPECT_CALL(*client().sub_popup_view(), HandleKeyPressEvent)
      .WillOnce(Return(false));
  EXPECT_CALL(*client().popup_view(), HandleKeyPressEvent).Times(1);
  EXPECT_FALSE(
      client().suggestion_controller(manager()).HandleKeyPressEvent(event));
}

// The second popup is also the second "sub_popup_level". This test asserts that
// the information regarding the popup level is passed on to the delegate.
TEST_F(AutofillPopupControllerImplTest, PopupForwardsSuggestionPosition) {
  base::WeakPtr<AutofillSuggestionController> sub_controller =
      client().suggestion_controller(manager()).OpenSubPopup(
          {0, 0, 10, 10}, {Suggestion(SuggestionType::kAddressEntry)},
          AutoselectFirstSuggestion(false));
  ASSERT_TRUE(sub_controller);
  test_api(static_cast<AutofillPopupControllerImpl&>(*sub_controller))
      .SetView(client().sub_popup_view()->GetWeakPtr());

  EXPECT_CALL(manager().external_delegate(),
              DidAcceptSuggestion(
                  _, EqualsSuggestionMetadata({.multi_index = {0, 0}}), _, _));

  task_environment()->FastForwardBy(base::Milliseconds(1000));
  sub_controller->AcceptSuggestion(
      /*index=*/0, AutofillMetrics::SuggestionAcceptedMethod::kMouse,
      /*was_obscured=*/false);
}

// Tests that opening a sub-popup hides any previously open sub-popup.
TEST_F(AutofillPopupControllerImplTest, OpenSubPopupHidesPreviousSubPopup) {
  NiceMock<MockAutofillPopupView> sub1_popup_view;
  NiceMock<MockAutofillPopupView> sub2_popup_view;
  ON_CALL(sub1_popup_view, Show).WillByDefault(Return(true));
  ON_CALL(sub2_popup_view, Show).WillByDefault(Return(true));

  EXPECT_CALL(*client().popup_view(), CreateSubPopupView)
      .WillOnce(Return(sub1_popup_view.GetWeakPtr()))
      .WillOnce(Return(sub2_popup_view.GetWeakPtr()));

  ShowSuggestions(manager(), {SuggestionType::kAddressEntry});
  AutofillSuggestionControllerForTest& controller =
      client().suggestion_controller(manager());

  base::WeakPtr<AutofillSuggestionController> sub1_controller =
      controller.OpenSubPopup({0, 0, 10, 10},
                              {Suggestion(SuggestionType::kAddressEntry)},
                              AutoselectFirstSuggestion(false));
  ASSERT_TRUE(sub1_controller);

  EXPECT_CALL(sub1_popup_view, Hide);
  base::WeakPtr<AutofillSuggestionController> sub2_controller =
      controller.OpenSubPopup({0, 0, 10, 10},
                              {Suggestion(SuggestionType::kAddressEntry)},
                              AutoselectFirstSuggestion(false));
  EXPECT_FALSE(sub1_controller);
  ASSERT_TRUE(sub2_controller);

  EXPECT_CALL(sub2_popup_view, Hide);
  controller.Hide(SuggestionHidingReason::kUserAborted);
  EXPECT_FALSE(sub2_controller);
}

// Tests that opening a sub-popup also closes the sub-popups of the previous
// one.
TEST_F(AutofillPopupControllerImplTest, OpenSubPopupHidesNestedSubPopups) {
  NiceMock<MockAutofillPopupView> sub1_popup_view;
  NiceMock<MockAutofillPopupView> sub1_child_popup_view;
  NiceMock<MockAutofillPopupView> sub2_popup_view;
  ON_CALL(sub1_popup_view, Show).WillByDefault(Return(true));
  ON_CALL(sub1_child_popup_view, Show).WillByDefault(Return(true));
  ON_CALL(sub2_popup_view, Show).WillByDefault(Return(true));
  ON_CALL(sub1_popup_view, CreateSubPopupView)
      .WillByDefault(Return(sub1_child_popup_view.GetWeakPtr()));
  EXPECT_CALL(*client().popup_view(), CreateSubPopupView)
      .WillOnce(Return(sub1_popup_view.GetWeakPtr()))
      .WillOnce(Return(sub2_popup_view.GetWeakPtr()));

  ShowSuggestions(manager(), {SuggestionType::kAddressEntry});
  AutofillSuggestionControllerForTest& controller =
      client().suggestion_controller(manager());
  base::WeakPtr<AutofillSuggestionController> sub1_controller =
      controller.OpenSubPopup({0, 0, 10, 10},
                              {Suggestion(SuggestionType::kAddressEntry)},
                              AutoselectFirstSuggestion(false));
  ASSERT_TRUE(sub1_controller);
  base::WeakPtr<AutofillSuggestionController> sub1_child_controller =
      static_cast<AutofillPopupController&>(*sub1_controller)
          .OpenSubPopup({0, 0, 10, 10},
                        {Suggestion(SuggestionType::kAddressEntry)},
                        AutoselectFirstSuggestion(false));
  ASSERT_TRUE(sub1_child_controller);

  {
    InSequence s;
    EXPECT_CALL(sub1_child_popup_view, Hide);
    EXPECT_CALL(sub1_popup_view, Hide);
  }
  base::WeakPtr<AutofillSuggestionController> sub2_controller =
      controller.OpenSubPopup({0, 0, 10, 10},
                              {Suggestion(SuggestionType::kAddressEntry)},
                              AutoselectFirstSuggestion(false));
  EXPECT_FALSE(sub1_child_controller);
  EXPECT_FALSE(sub1_controller);
  EXPECT_TRUE(sub2_controller);
}

// Tests that nested sub-popups are hidden only once each, even if closing the
// innermost one hides the root popup.
TEST_F(AutofillPopupControllerImplTest,
       HideSubPopupHidesNestedSubPopupsOnceIfRootHidesWhileClosing) {
  base::HistogramTester histogram_tester;
  NiceMock<MockAutofillPopupView> sub_popup_view;
  NiceMock<MockAutofillPopupView> sub_child_popup_view;
  ON_CALL(sub_popup_view, Show).WillByDefault(Return(true));
  ON_CALL(sub_child_popup_view, Show).WillByDefault(Return(true));
  ON_CALL(sub_popup_view, CreateSubPopupView)
      .WillByDefault(Return(sub_child_popup_view.GetWeakPtr()));
  EXPECT_CALL(*client().popup_view(), CreateSubPopupView)
      .WillOnce(Return(sub_popup_view.GetWeakPtr()));

  ShowSuggestions(manager(), {SuggestionType::kAddressEntry});
  AutofillSuggestionControllerForTest& controller =
      client().suggestion_controller(manager());
  base::WeakPtr<AutofillSuggestionController> sub_controller =
      controller.OpenSubPopup({0, 0, 10, 10},
                              {Suggestion(SuggestionType::kAddressEntry)},
                              AutoselectFirstSuggestion(false));
  ASSERT_TRUE(sub_controller);
  ASSERT_TRUE(static_cast<AutofillPopupController&>(*sub_controller)
                  .OpenSubPopup({0, 0, 10, 10},
                                {Suggestion(SuggestionType::kAddressEntry)},
                                AutoselectFirstSuggestion(false)));

  EXPECT_CALL(sub_child_popup_view, Hide).WillOnce([&controller] {
    controller.Hide(SuggestionHidingReason::kUserAborted);
  });
  EXPECT_CALL(sub_popup_view, Hide);
  controller.HideSubPopup();
  EXPECT_FALSE(sub_controller);

  // One sample for each of the two sub-popups and one for the root popup.
  histogram_tester.ExpectBucketCount(
      "Autofill.PopupHidingReason",
      SuggestionHidingReason::kExpandedSuggestionCollapsedSubPopup, 2);
  histogram_tester.ExpectBucketCount("Autofill.PopupHidingReason",
                                     SuggestionHidingReason::kUserAborted, 1);
}

// Tests that no sub-popup is opened if closing the previous sub-popup hides the
// parent popup as well.
TEST_F(AutofillPopupControllerImplTest,
       OpenSubPopupReturnsNullIfParentHidesWhileClosingPreviousSubPopup) {
  base::HistogramTester histogram_tester;
  ON_CALL(*client().sub_popup_view(), Show).WillByDefault(Return(true));
  ShowSuggestions(manager(), {SuggestionType::kAddressEntry});
  AutofillSuggestionControllerForTest& controller =
      client().suggestion_controller(manager());
  ASSERT_TRUE(controller.OpenSubPopup(
      {0, 0, 10, 10}, {Suggestion(SuggestionType::kAddressEntry)},
      AutoselectFirstSuggestion(false)));

  EXPECT_CALL(*client().sub_popup_view(), Hide).WillOnce([&controller] {
    controller.Hide(SuggestionHidingReason::kUserAborted);
  });
  EXPECT_FALSE(controller.OpenSubPopup(
      {0, 0, 10, 10}, {Suggestion(SuggestionType::kAddressEntry)},
      AutoselectFirstSuggestion(false)));
  // A sub-popup opened regardless would fail to get a view and hide again.
  histogram_tester.ExpectBucketCount("Autofill.PopupHidingReason",
                                     SuggestionHidingReason::kViewDestroyed, 0);
}

// Tests that a popup whose delegate is gone opens no sub-popup.
TEST_F(AutofillPopupControllerImplTest,
       OpenSubPopupWithoutDelegateReturnsNull) {
  base::HistogramTester histogram_tester;
  ShowSuggestions(manager(), {SuggestionType::kAddressEntry});
  AutofillSuggestionControllerForTest& controller =
      client().suggestion_controller(manager());
  DestroyDelegate(manager());

  EXPECT_FALSE(controller.OpenSubPopup(
      {0, 0, 10, 10}, {Suggestion(SuggestionType::kAddressEntry)},
      AutoselectFirstSuggestion(false)));
  // A sub-popup opened regardless would hide itself right away.
  histogram_tester.ExpectTotalCount("Autofill.PopupHidingReason", 0);
}

// Tests that a sub-popup whose parent is gone still reports itself as a
// sub-popup, creates no root view in `Show()`, and hides with
// `kViewDestroyed`.
TEST_F(AutofillPopupControllerImplTest,
       SubPopupWithExpiredParentDoesNotCreateRootView) {
  // The controller deletes itself asynchronously when hidden.
  auto* sub_controller = new NiceMock<TestSubPopupController>(
      manager().external_delegate().GetWeakPtrForTest(), web_contents(),
      PopupControllerCommon(
          FormGlobalId(manager().driver().GetFrameToken(), FormRendererId()),
          FieldGlobalId(manager().driver().GetFrameToken(), FieldRendererId()),
          gfx::RectF(), base::i18n::UNKNOWN_DIRECTION),
      /*parent=*/base::WeakPtr<AutofillPopupControllerImpl>());
  ON_CALL(*sub_controller, Hide)
      .WillByDefault([sub_controller](SuggestionHidingReason reason) {
        sub_controller->DoHide(reason);
      });
  base::WeakPtr<AutofillPopupController> weak_sub_controller =
      sub_controller->GetWeakPtr();

  EXPECT_EQ(test_api(*sub_controller).GetPopupLevel(), 1);
  EXPECT_THAT(test_api(*sub_controller).GetPopupMetadata().multi_index,
              ElementsAre(0u));

  // `Show()` must not fall back to creating a root view or notify the delegate
  // as if a root popup hid.
  EXPECT_CALL(*sub_controller, container_view).Times(0);
  EXPECT_CALL(manager().external_delegate(), OnSuggestionsShown).Times(0);
  EXPECT_CALL(manager().external_delegate(), OnSuggestionsHidden).Times(0);
  EXPECT_CALL(*sub_controller, Hide(SuggestionHidingReason::kViewDestroyed));
  sub_controller->Show(
      AutofillSuggestionController::GenerateSuggestionUiSessionId(),
      {Suggestion(SuggestionType::kAddressEntry)},
      AutofillSuggestionTriggerSource::kFormControlElementClicked,
      AutoselectFirstSuggestion(false),
      AutofillSuggestionsIgnoreFocusLoss(false));
  EXPECT_FALSE(test_api(*sub_controller).view());
  EXPECT_FALSE(weak_sub_controller);
  task_environment()->RunUntilIdle();
}

TEST_F(AutofillPopupControllerImplTest,
       SelectSuggestionWithoutDelegateHidesPopup) {
  ShowSuggestions(manager(), {SuggestionType::kAddressEntry});
  AutofillSuggestionControllerForTest& controller =
      client().suggestion_controller(manager());
  DestroyDelegate(manager());

  base::HistogramTester histogram_tester;
  EXPECT_CALL(controller, Hide(SuggestionHidingReason::kStaleData));
  controller.SelectSuggestion(/*index=*/0);
  histogram_tester.ExpectTotalCount("Autofill.PopupInteraction.PopupLevel.0",
                                    0);
}

TEST_F(AutofillPopupControllerImplTest,
       AcceptSuggestionWithoutDelegateHidesPopup) {
  ShowSuggestions(manager(), {SuggestionType::kAddressEntry});
  AutofillSuggestionControllerForTest& controller =
      client().suggestion_controller(manager());
  controller.OnPopupPainted();
  task_environment()->FastForwardBy(
      AutofillSuggestionController::kIgnoreEarlyClicksOnSuggestionsDuration);
  DestroyDelegate(manager());

  base::HistogramTester histogram_tester;
  EXPECT_CALL(controller, Hide(SuggestionHidingReason::kStaleData));
  controller.AcceptSuggestion(
      /*index=*/0, AutofillMetrics::SuggestionAcceptedMethod::kMouse,
      /*was_obscured=*/false);
  histogram_tester.ExpectTotalCount("Autofill.SuggestionAccepted.Method", 0);
  histogram_tester.ExpectTotalCount("Autofill.PopupInteraction.PopupLevel.0",
                                    0);
}

TEST_F(AutofillPopupControllerImplTest,
       RemoveSuggestionWithoutDelegateHidesPopup) {
  ShowSuggestions(manager(), {SuggestionType::kAddressEntry});
  AutofillSuggestionControllerForTest& controller =
      client().suggestion_controller(manager());
  DestroyDelegate(manager());

  EXPECT_CALL(controller, Hide(SuggestionHidingReason::kStaleData));
  EXPECT_FALSE(controller.RemoveSuggestion(/*list_index=*/0));
}

// Tests the post-removal delegate guard in `RemoveSuggestion()` in case
// removing a suggestion destroys the delegate re-entrantly.
TEST_F(AutofillPopupControllerImplTest,
       RemoveSuggestionHidesPopupIfDelegateIsDestroyedOnRemoval) {
  ShowSuggestions(manager(), {SuggestionType::kAddressEntry,
                              SuggestionType::kAddressEntry});
  AutofillSuggestionControllerForTest& controller =
      client().suggestion_controller(manager());

  EXPECT_CALL(manager().external_delegate(), RemoveSuggestion)
      .WillOnce([this](const Suggestion&) {
        DestroyDelegate(manager());
        return true;
      });
  EXPECT_CALL(*client().popup_view(), OnSuggestionsChanged).Times(0);
  EXPECT_CALL(controller, Hide(SuggestionHidingReason::kStaleData));
  EXPECT_TRUE(controller.RemoveSuggestion(/*list_index=*/0));
}

TEST_F(AutofillPopupControllerImplTest, ShowWithoutDelegateHidesPopup) {
  ShowSuggestions(manager(), {SuggestionType::kAddressEntry});
  AutofillSuggestionControllerForTest& controller =
      client().suggestion_controller(manager());
  DestroyDelegate(manager());

  EXPECT_CALL(controller, Hide(SuggestionHidingReason::kStaleData));
  ShowSuggestions(manager(), {SuggestionType::kAddressEntry});
}

TEST_F(AutofillPopupControllerImplTest,
       ShowHidesPopupIfDelegateIsDestroyedWhileUpdatingView) {
  ShowSuggestions(manager(), {SuggestionType::kAddressEntry});
  AutofillSuggestionControllerForTest& controller =
      client().suggestion_controller(manager());

  EXPECT_CALL(*client().popup_view(), OnSuggestionsChanged)
      .WillOnce([this](bool) {
        DestroyDelegate(manager());
        // The view itself stays open.
        return true;
      });
  EXPECT_CALL(controller, Hide(SuggestionHidingReason::kStaleData));
  ShowSuggestions(manager(), {SuggestionType::kAddressEntry});
}

// Tests that the delegate isn't told about shown suggestions if updating the
// view hides the popup.
TEST_F(AutofillPopupControllerImplTest,
       ShowDoesNotNotifyDelegateIfUpdatingViewHidesPopup) {
  ShowSuggestions(manager(), {SuggestionType::kAddressEntry});
  AutofillSuggestionControllerForTest& controller =
      client().suggestion_controller(manager());

  base::HistogramTester histogram_tester;
  EXPECT_CALL(*client().popup_view(), OnSuggestionsChanged)
      .WillOnce([&controller](bool) {
        controller.Hide(SuggestionHidingReason::kInsufficientSpace);
        return false;
      });
  EXPECT_CALL(manager().external_delegate(), OnSuggestionsShown).Times(0);
  ShowSuggestions(manager(), {SuggestionType::kAddressEntry});
  histogram_tester.ExpectTotalCount("Autofill.PopupInteraction.PopupLevel.0",
                                    0);
}

TEST_F(AutofillPopupControllerImplTest,
       UnselectSuggestionAndGetMainFillingProductWorkWithoutDelegate) {
  ShowSuggestions(manager(), {SuggestionType::kAddressEntry});
  AutofillSuggestionControllerForTest& controller =
      client().suggestion_controller(manager());
  DestroyDelegate(manager());

  controller.UnselectSuggestion();
  EXPECT_EQ(controller.GetMainFillingProduct(), FillingProduct::kNone);
  // Neither call hides the popup.
  EXPECT_TRUE(controller.GetUiSessionId().has_value());
}

// Tests that a popup whose delegate is gone is not recycled, even if the caller
// passes a delegate that is gone, too.
TEST_F(AutofillPopupControllerImplTest, MayRecycleIsFalseWithoutDelegate) {
  ShowSuggestions(manager(), {SuggestionType::kAddressEntry});
  AutofillSuggestionControllerForTest& controller =
      client().suggestion_controller(manager());
  const LocalFrameToken frame_token = controller.GetAnchorFrameToken();
  const AutofillSuggestionTriggerSource trigger_source =
      controller.GetSuggestionTriggerSource();
  ASSERT_TRUE(
      controller.MayRecycle(manager().external_delegate().GetWeakPtrForTest(),
                            web_contents(), frame_token, trigger_source));

  DestroyDelegate(manager());
  EXPECT_FALSE(controller.MayRecycle(/*delegate=*/nullptr, web_contents(),
                                     frame_token, trigger_source));
}

TEST_F(AutofillPopupControllerImplTest, AcceptSuggestionForwardsWasObscured) {
  ShowSuggestions(manager(), {SuggestionType::kAddressEntry});
  client().suggestion_controller(manager()).OnPopupPainted();
  EXPECT_CALL(
      manager().external_delegate(),
      DidAcceptSuggestion(
          _,
          EqualsSuggestionMetadata({.multi_index = {0}, .was_obscured = true}),
          _, _));

  task_environment()->FastForwardBy(base::Milliseconds(1000));
  client().suggestion_controller(manager()).AcceptSuggestion(
      /*index=*/0, AutofillMetrics::SuggestionAcceptedMethod::kMouse,
      /*was_obscured=*/true);
}

// Tests that unacceptable suggestions cannot be accepted.
TEST_F(AutofillPopupControllerImplTest, DoesNotAcceptUnacceptableSuggestions) {
  Suggestion suggestion(u"Open the pod bay doors, HAL",
                        SuggestionType::kAutocompleteEntry);
  suggestion.acceptability =
      Suggestion::Acceptability::kSelectableButUnacceptable;
  ShowSuggestions(manager(), {std::move(suggestion)});

  EXPECT_CALL(manager().external_delegate(), DidAcceptSuggestion).Times(0);
  task_environment()->FastForwardBy(base::Milliseconds(1000));
  client().suggestion_controller(manager()).AcceptSuggestion(
      /*index=*/0, AutofillMetrics::SuggestionAcceptedMethod::kMouse,
      /*was_obscured=*/false);
}

// Tests that unselectable suggestions cannot be selected.
TEST_F(AutofillPopupControllerImplTest, DoesNotSelectUnselectableSuggestions) {
  Suggestion suggestion(u"I'm sorry, Dave. I'm afraid I can't do that.",
                        SuggestionType::kAutocompleteEntry);
  suggestion.acceptability =
      Suggestion::Acceptability::kUnselectableAndUnacceptable;
  ShowSuggestions(manager(), {std::move(suggestion)});

  EXPECT_CALL(manager().external_delegate(), DidSelectSuggestion).Times(0);
  task_environment()->FastForwardBy(base::Milliseconds(1000));
  client().suggestion_controller(manager()).SelectSuggestion(/*index=*/0);
}

// Tests that suggestions that are selectable but unacceptable can still be
// selected.
TEST_F(AutofillPopupControllerImplTest,
       SelectsSelectableButUnacceptableSuggestions) {
  Suggestion suggestion(u"Alright, Dave.", SuggestionType::kAutocompleteEntry);
  suggestion.acceptability =
      Suggestion::Acceptability::kSelectableButUnacceptable;
  ShowSuggestions(manager(), {std::move(suggestion)});

  EXPECT_CALL(manager().external_delegate(), DidSelectSuggestion);
  task_environment()->FastForwardBy(base::Milliseconds(1000));
  client().suggestion_controller(manager()).SelectSuggestion(/*index=*/0);
}

// Tests that the accidental click safety bounds checks are ignored for
// proactive Gmail OTP suggestions.
TEST_F(AutofillPopupControllerImplTest, IgnoreClickOutsideCheckForGmailOtp) {
  ShowSuggestions(
      manager(), {SuggestionType::kAddressEntry},
      AutofillSuggestionTriggerSource::kGmailOneTimePasswordAvailable);
  test::GenerateTestAutofillPopup(&manager().external_delegate());
  EXPECT_TRUE(client()
                  .suggestion_controller(manager())
                  .ShouldIgnoreMouseObservedOutsideItemBoundsCheck());
}

// Tests that Compose saved state notification popup gets hidden after 2
// seconds, but not after 1 second.
TEST_F(AutofillPopupControllerImplTest,
       TimedHideComposeSavedStateNotification) {
  ShowSuggestions(manager(), {SuggestionType::kComposeSavedStateNotification});
  test::GenerateTestAutofillPopup(&manager().external_delegate());
  ::testing::MockFunction<void()> check;
  {
    ::testing::InSequence s;
    EXPECT_CALL(check, Call);
    EXPECT_CALL(client().suggestion_controller(manager()),
                Hide(SuggestionHidingReason::kFadeTimerExpired));
  }
  task_environment()->FastForwardBy(base::Seconds(1));
  check.Call();
  task_environment()->FastForwardBy(base::Seconds(1));
  Mock::VerifyAndClearExpectations(&client().suggestion_controller(manager()));
}

TEST_F(AutofillPopupControllerImplTest,
       PopupHidesOnWebContentsFocusLossIfViewIsNotFocused) {
  ShowSuggestions(manager(), {SuggestionType::kAddressEntry});

  EXPECT_CALL(*client().popup_view(), HasFocus).WillOnce(Return(false));
  EXPECT_CALL(*client().popup_view(), Hide);
  client().suggestion_controller(manager()).Hide(
      SuggestionHidingReason::kFocusChanged);

  Mock::VerifyAndClearExpectations(client().popup_view());
}

TEST_F(AutofillPopupControllerImplTest,
       PopupDoesntHideOnWebContentsFocusLossIfViewIsFocused) {
  ShowSuggestions(manager(), {SuggestionType::kAddressEntry});

  EXPECT_CALL(*client().popup_view(), HasFocus).WillOnce(Return(true));
  EXPECT_CALL(*client().popup_view(), Hide).Times(0);
  client().suggestion_controller(manager()).Hide(
      SuggestionHidingReason::kFocusChanged);

  Mock::VerifyAndClearExpectations(client().popup_view());
}

// Tests that focus loss does not hide the popup if the
// `AutofillSuggestionsIgnoreFocusLoss` parameter is set to `true`.
TEST_F(AutofillPopupControllerImplTest,
       PopupDoesNotHideOnFocusLossIfParameterIsSet) {
  ShowSuggestions(manager(), {SuggestionType::kFillAutofillAi},
                  AutofillSuggestionTriggerSource::kFormControlElementClicked,
                  AutofillSuggestionsIgnoreFocusLoss(true));

  ON_CALL(*client().popup_view(), HasFocus).WillByDefault(Return(false));
  EXPECT_CALL(*client().popup_view(), Hide).Times(0);
  client().suggestion_controller(manager()).Hide(
      SuggestionHidingReason::kFocusChanged);

  Mock::VerifyAndClearExpectations(client().popup_view());
}

TEST_F(AutofillPopupControllerImplTest,
       PopupDoesntHideOnEndEditingFromRendererIfViewIsFocused) {
  ShowSuggestions(manager(), {SuggestionType::kAddressEntry});

  EXPECT_CALL(*client().popup_view(), HasFocus).WillOnce(Return(true));
  EXPECT_CALL(*client().popup_view(), Hide).Times(0);
  client().suggestion_controller(manager()).Hide(
      SuggestionHidingReason::kEndEditing);

  Mock::VerifyAndClearExpectations(client().popup_view());
}

// Tests that a main frame resize event with an unchanged size does not hide the
// popup.
TEST_F(AutofillPopupControllerImplTest,
       PrimaryMainFrameResizeIgnoredWhenSizeUnchanged) {
  ShowSuggestions(manager(), {SuggestionType::kAddressEntry});

  AutofillPopupHideHelper* hide_helper =
      test_api(client().suggestion_controller(manager())).popup_hide_helper();
  ASSERT_TRUE(hide_helper);
  content::WebContentsObserver& observer = *hide_helper;

  EXPECT_CALL(*client().popup_view(), Hide).Times(0);
  observer.PrimaryMainFrameWasResized(/*width_changed=*/false);

  Mock::VerifyAndClearExpectations(client().popup_view());
}

// Tests that a main frame resize event with a changed size hides the popup.
TEST_F(AutofillPopupControllerImplTest,
       PrimaryMainFrameResizeHidesPopupWhenSizeChanged) {
  ShowSuggestions(manager(), {SuggestionType::kAddressEntry});

  AutofillPopupHideHelper* hide_helper =
      test_api(client().suggestion_controller(manager())).popup_hide_helper();
  ASSERT_TRUE(hide_helper);
  content::WebContentsObserver& observer = *hide_helper;

  const gfx::Size current_size = web_contents()->GetSize();
  web_contents()->Resize(
      gfx::Rect(current_size.width() + 10, current_size.height() + 10));

  EXPECT_CALL(*client().popup_view(), Hide);
  observer.PrimaryMainFrameWasResized(/*width_changed=*/true);

  Mock::VerifyAndClearExpectations(client().popup_view());
}

// Tests that a committed cross-document navigation in the anchored frame hides
// the popup.
TEST_F(AutofillPopupControllerImplTest,
       DidFinishNavigationHidesPopupOnSameRfhNavigation) {
  ShowSuggestions(manager(), {SuggestionType::kAddressEntry});

  AutofillPopupHideHelper* hide_helper =
      test_api(client().suggestion_controller(manager())).popup_hide_helper();
  ASSERT_TRUE(hide_helper);
  content::WebContentsObserver& observer = *hide_helper;

  content::MockNavigationHandle nav_handle(GURL("https://foo.com/next"),
                                           main_frame());
  nav_handle.set_has_committed(true);
  nav_handle.set_is_same_document(false);

  EXPECT_CALL(*client().popup_view(), Hide);
  observer.DidFinishNavigation(&nav_handle);

  Mock::VerifyAndClearExpectations(client().popup_view());
}

// Tests that a same-document navigation in the anchored frame does not hide
// the popup.
TEST_F(AutofillPopupControllerImplTest,
       DidFinishNavigationIgnoredForSameDocument) {
  ShowSuggestions(manager(), {SuggestionType::kAddressEntry});

  AutofillPopupHideHelper* hide_helper =
      test_api(client().suggestion_controller(manager())).popup_hide_helper();
  ASSERT_TRUE(hide_helper);
  content::WebContentsObserver& observer = *hide_helper;

  content::MockNavigationHandle nav_handle(GURL("https://foo.com/#section"),
                                           main_frame());
  nav_handle.set_has_committed(true);
  nav_handle.set_is_same_document(true);

  EXPECT_CALL(*client().popup_view(), Hide).Times(0);
  observer.DidFinishNavigation(&nav_handle);

  Mock::VerifyAndClearExpectations(client().popup_view());
}

// Tests that an uncommitted navigation in the anchored frame does not hide the
// popup.
TEST_F(AutofillPopupControllerImplTest,
       DidFinishNavigationIgnoredWhenNotCommitted) {
  ShowSuggestions(manager(), {SuggestionType::kAddressEntry});

  AutofillPopupHideHelper* hide_helper =
      test_api(client().suggestion_controller(manager())).popup_hide_helper();
  ASSERT_TRUE(hide_helper);
  content::WebContentsObserver& observer = *hide_helper;

  content::MockNavigationHandle nav_handle(GURL("https://foo.com/next"),
                                           main_frame());
  nav_handle.set_has_committed(false);
  nav_handle.set_is_same_document(false);

  EXPECT_CALL(*client().popup_view(), Hide).Times(0);
  observer.DidFinishNavigation(&nav_handle);

  Mock::VerifyAndClearExpectations(client().popup_view());
}

// Tests that a committed navigation in a frame other than the anchored frame
// does not hide the popup.
TEST_F(AutofillPopupControllerImplTest,
       DidFinishNavigationIgnoredForOtherFrame) {
  ShowSuggestions(manager(), {SuggestionType::kAddressEntry});

  content::RenderFrameHost* child_rfh = CreateAndNavigateChildFrame(
      main_frame(), GURL("https://bar.com"), "child");

  AutofillPopupHideHelper* hide_helper =
      test_api(client().suggestion_controller(manager())).popup_hide_helper();
  ASSERT_TRUE(hide_helper);
  content::WebContentsObserver& observer = *hide_helper;

  content::MockNavigationHandle nav_handle(GURL("https://bar.com/next"),
                                           child_rfh);
  nav_handle.set_has_committed(true);
  nav_handle.set_is_same_document(false);

  EXPECT_CALL(*client().popup_view(), Hide).Times(0);
  observer.DidFinishNavigation(&nav_handle);

  Mock::VerifyAndClearExpectations(client().popup_view());
}

// Tests that calling Show() when the popup view has focus but the focused
// frame is null (e.g. because it was detached) does not cause a crash due to
// a null pointer dereference.
TEST_F(AutofillPopupControllerImplTest,
       ShowWithFocusedViewAndNullFocusedFrame_NoCrash) {
  ShowSuggestions(manager(), {SuggestionType::kAddressEntry});

  EXPECT_CALL(*client().popup_view(), HasFocus).WillRepeatedly(Return(true));

  content::RenderFrameHost* child_rfh =
      content::RenderFrameHostTester::For(main_frame())->AppendChild("child");
  FocusWebContentsOnFrame(child_rfh);
  content::RenderFrameHostTester::For(child_rfh)->Detach();
  ASSERT_EQ(web_contents()->GetFocusedFrame(), nullptr);

  // This should not crash.
  client().suggestion_controller(manager()).Show(
      AutofillSuggestionController::GenerateSuggestionUiSessionId(),
      {Suggestion(u"Search Query", SuggestionType::kAddressEntry)},
      AutofillSuggestionTriggerSource::kFormControlElementClicked,
      AutoselectFirstSuggestion(false),
      AutofillSuggestionsIgnoreFocusLoss(false));
}

// Verifies that Show() hides immediately when the anchor RenderFrameHost is
// active in the frame tree but its renderer is no longer live.
TEST_F(AutofillPopupControllerImplTest, HideWhenShowingInNonLiveFrame) {
  content::RenderFrameHost* child_rfh = CreateAndNavigateChildFrame(
      main_frame(), GURL("https://bar.com"), "child");
  const LocalFrameToken child_token(child_rfh->GetFrameToken().value());

  static_cast<content::MockRenderProcessHost*>(child_rfh->GetProcess())
      ->SimulateCrash();
  ASSERT_TRUE(child_rfh->IsActive());
  ASSERT_FALSE(child_rfh->IsRenderFrameLive());

  auto* controller = new AutofillSuggestionControllerForTest(
      manager().external_delegate().GetWeakPtrForTest(), web_contents(),
      child_token, gfx::RectF());
  test_api(*controller).SetView(client().popup_view()->GetWeakPtr());
  EXPECT_CALL(*controller, Hide(SuggestionHidingReason::kNoFrameHasFocus))
      .WillOnce([controller](SuggestionHidingReason reason) {
        controller->DoHide(reason);
      });
  EXPECT_CALL(*client().popup_view(), OnSuggestionsChanged).Times(0);

  FocusWebContentsOnFrame(child_rfh);
  controller->Show(
      AutofillSuggestionController::GenerateSuggestionUiSessionId(),
      {Suggestion(u"Address entry", SuggestionType::kAddressEntry)},
      AutofillSuggestionTriggerSource::kFormControlElementClicked,
      AutoselectFirstSuggestion(false),
      AutofillSuggestionsIgnoreFocusLoss(false));
}

// Verifies that Show() does not crash when registering the key press handler
// if the anchor RenderFrameHost is detached during view update.
TEST_F(AutofillPopupControllerImplTest,
       ShowHandlesAnchorFrameDestroyedDuringViewUpdate) {
  content::RenderFrameHost* child_rfh = CreateAndNavigateChildFrame(
      main_frame(), GURL("https://bar.com"), "child");
  const LocalFrameToken child_token(child_rfh->GetFrameToken().value());
  const content::WeakDocumentPtr weak_child = child_rfh->GetWeakDocumentPtr();
  ASSERT_TRUE(child_rfh->IsActive());
  ASSERT_TRUE(child_rfh->IsRenderFrameLive());

  auto* controller = new AutofillSuggestionControllerForTest(
      manager().external_delegate().GetWeakPtrForTest(), web_contents(),
      child_token, gfx::RectF());
  test_api(*controller).SetView(client().popup_view()->GetWeakPtr());
  EXPECT_CALL(*controller, Hide(SuggestionHidingReason::kRendererEvent))
      .WillOnce([controller](SuggestionHidingReason reason) {
        controller->DoHide(reason);
      });

  EXPECT_CALL(*client().popup_view(), OnSuggestionsChanged).WillOnce([&](bool) {
    content::RenderFrameHostTester::For(child_rfh)->Detach();
    EXPECT_EQ(weak_child.AsRenderFrameHostIfValid(), nullptr);
    return true;
  });

  FocusWebContentsOnFrame(child_rfh);
  controller->Show(
      AutofillSuggestionController::GenerateSuggestionUiSessionId(),
      {Suggestion(u"Address entry", SuggestionType::kAddressEntry)},
      AutofillSuggestionTriggerSource::kFormControlElementClicked,
      AutoselectFirstSuggestion(false),
      AutofillSuggestionsIgnoreFocusLoss(false));
}

TEST_F(AutofillPopupControllerImplTest,
       RemoveAutocompleteSuggestion_IgnoresClickOutsideCheck) {
  ShowSuggestions(manager(), {SuggestionType::kAutocompleteEntry,
                              SuggestionType::kAutocompleteEntry});

  // Generate a popup, so it can be hidden later. It doesn't matter what the
  // external_delegate thinks is being shown in the process, since we are just
  // testing the popup here.
  test::GenerateTestAutofillPopup(&manager().external_delegate());

  EXPECT_CALL(manager().external_delegate(),
              RemoveSuggestion(
                  Field(&Suggestion::type, SuggestionType::kAutocompleteEntry)))
      .WillOnce(Return(true));
  // Remove the first entry. The popup should be redrawn since its size has
  // changed.
  EXPECT_CALL(*client().popup_view(),
              OnSuggestionsChanged(/*prefer_prev_arrow_side=*/false));
  EXPECT_TRUE(client().suggestion_controller(manager()).RemoveSuggestion(0));
  Mock::VerifyAndClearExpectations(client().popup_view());

  EXPECT_TRUE(client()
                  .suggestion_controller(manager())
                  .ShouldIgnoreMouseObservedOutsideItemBoundsCheck());
}

// Tests that if the popup is shown in the *main frame*, changing the zoom hides
// the popup.
TEST_F(AutofillPopupControllerImplTest, HideInMainFrameOnZoomChange) {
  zoom::ZoomController::CreateForWebContents(web_contents());
  ShowSuggestions(manager(), {SuggestionType::kAddressEntry});
  test::GenerateTestAutofillPopup(&manager().external_delegate());
  // Triggered by OnZoomChanged().
  EXPECT_CALL(client().suggestion_controller(manager()),
              Hide(SuggestionHidingReason::kContentAreaMoved));
  auto* zoom_controller = zoom::ZoomController::FromWebContents(web_contents());
  zoom_controller->SetZoomLevel(zoom_controller->GetZoomLevel() + 1.0);
  // Verify and clear before TearDown() closes the popup.
  Mock::VerifyAndClearExpectations(&client().suggestion_controller(manager()));
}

TEST_F(AutofillPopupControllerImplTest,
       SuggestionFiltering_NoFilteringByDefault) {
  AutofillPopupController& controller =
      client().suggestion_controller(manager());
  ShowSuggestions(manager(),
                  {Suggestion(u"abc", SuggestionType::kAutocompleteEntry)});

  EXPECT_EQ(controller.GetSuggestions().size(), 1u);
  EXPECT_EQ(controller.GetSuggestionFilterMatches().size(), 0u);
}

TEST_F(AutofillPopupControllerImplTest,
       SuggestionFiltering_SuggestionChangeNotifications) {
  AutofillPopupController& controller =
      client().suggestion_controller(manager());
  ShowSuggestions(manager(),
                  {
                      Suggestion(u"abc", SuggestionType::kAutocompleteEntry),
                      Suggestion(u"axx", SuggestionType::kAutocompleteEntry),
                  });

  EXPECT_CALL(*client().popup_view(),
              OnSuggestionsChanged(/*prefer_prev_arrow_side=*/true));
  controller.SetFilter(AutofillPopupController::StringFilter(u"ab"),
                       AutofillPopupController::FilterSource::kInputChanged);

  EXPECT_CALL(*client().popup_view(),
              OnSuggestionsChanged(/*prefer_prev_arrow_side=*/true));
  controller.SetFilter(std::nullopt,
                       AutofillPopupController::FilterSource::kInputChanged);
}

TEST_F(AutofillPopupControllerImplTest,
       OnSuggestionsChanged_PreferPrevArrowSide_True) {
  ShowSuggestions(manager(), {SuggestionType::kCreditCardEntry});

  test_api(static_cast<AutofillPopupControllerImpl&>(
               client().suggestion_controller(manager())))
      .SetPreferPrevArrowSideOnSuggestionsUpdate(true);

  EXPECT_CALL(*client().popup_view(),
              OnSuggestionsChanged(/*prefer_prev_arrow_side=*/true));

  client().suggestion_controller(manager()).OnSuggestionsChanged();
}

TEST_F(AutofillPopupControllerImplTest,
       OnSuggestionsChanged_PreferPrevArrowSide_False) {
  ShowSuggestions(manager(), {SuggestionType::kCreditCardEntry});

  test_api(static_cast<AutofillPopupControllerImpl&>(
               client().suggestion_controller(manager())))
      .SetPreferPrevArrowSideOnSuggestionsUpdate(false);

  EXPECT_CALL(*client().popup_view(),
              OnSuggestionsChanged(/*prefer_prev_arrow_side=*/false));

  client().suggestion_controller(manager()).OnSuggestionsChanged();
}

TEST_F(AutofillPopupControllerImplTest, SuggestionFiltering_MatchingMainText) {
  AutofillPopupController& controller =
      client().suggestion_controller(manager());
  ShowSuggestions(manager(),
                  {
                      Suggestion(u"abc", SuggestionType::kAutocompleteEntry),
                      Suggestion(u"abx", SuggestionType::kAutocompleteEntry),
                      Suggestion(u"axx", SuggestionType::kAutocompleteEntry),
                  });

  EXPECT_EQ(controller.GetSuggestions().size(), 3u);
  EXPECT_EQ(controller.GetSuggestionFilterMatches().size(), 0u);

  controller.SetFilter(AutofillPopupController::StringFilter(u"Ab"),
                       AutofillPopupController::FilterSource::kInputChanged);
  EXPECT_EQ(controller.GetSuggestions().size(), 2u);
  EXPECT_EQ(controller.GetSuggestionFilterMatches().size(), 2u);
  EXPECT_THAT(controller.GetSuggestionFilterMatches(),
              ::testing::ElementsAre(
                  std::optional<AutofillPopupController::SuggestionFilterMatch>(
                      AutofillPopupController::SuggestionFilterMatch{
                          .main_text_match = gfx::Range(0, 2),
                      }),
                  std::optional<AutofillPopupController::SuggestionFilterMatch>(
                      AutofillPopupController::SuggestionFilterMatch{
                          .main_text_match = gfx::Range(0, 2),
                      })));

  controller.SetFilter(AutofillPopupController::StringFilter(u"abcdefg"),
                       AutofillPopupController::FilterSource::kInputChanged);
  EXPECT_EQ(controller.GetSuggestions().size(), 0u);
  EXPECT_EQ(controller.GetSuggestionFilterMatches().size(), 0u);

  controller.SetFilter(std::nullopt,
                       AutofillPopupController::FilterSource::kInputChanged);
  EXPECT_EQ(controller.GetSuggestions().size(), 3u);
  EXPECT_EQ(controller.GetSuggestionFilterMatches().size(), 0u);
}

// Tests that suggestion filter match has correct range when the suggestion
// contains characters that change their length after lowercasing.
TEST_F(AutofillPopupControllerImplTest,
       SuggestionFiltering_MatchingMainText_SuggestionLengthChangingCase) {
  AutofillPopupController& controller =
      client().suggestion_controller(manager());

  // "e\u0301" is "e" with a combining acute accent (length 2 in UTF-16).
  // Searching for "e" should match it and return length 2.
  ShowSuggestions(
      manager(), {
                     Suggestion(u"e\u0301", SuggestionType::kAutocompleteEntry),
                 });

  controller.SetFilter(AutofillPopupController::StringFilter(u"e"),
                       AutofillPopupController::FilterSource::kInputChanged);

  EXPECT_EQ(controller.GetSuggestions().size(), 1u);
  EXPECT_EQ(controller.GetSuggestionFilterMatches().size(), 1u);

  // The match range should be (0, 2) in "e\u0301" (length 2).
  EXPECT_THAT(controller.GetSuggestionFilterMatches(),
              ::testing::ElementsAre(
                  std::optional<AutofillPopupController::SuggestionFilterMatch>(
                      AutofillPopupController::SuggestionFilterMatch{
                          .main_text_match = gfx::Range(0, 2),
                      })));
}

TEST_F(AutofillPopupControllerImplTest,
       SuggestionFiltering_SuggestionIsDeletedFromFilteredList) {
  AutofillPopupController& controller =
      client().suggestion_controller(manager());
  ShowSuggestions(manager(),
                  {
                      Suggestion(u"abc", SuggestionType::kAutocompleteEntry),
                      Suggestion(u"abx", SuggestionType::kAutocompleteEntry),
                      Suggestion(u"axx", SuggestionType::kAutocompleteEntry),
                  });

  controller.SetFilter(AutofillPopupController::StringFilter(u"ab"),
                       AutofillPopupController::FilterSource::kInputChanged);
  EXPECT_EQ(controller.GetSuggestions().size(), 2u);

  EXPECT_CALL(manager().external_delegate(), RemoveSuggestion)
      .WillOnce(Return(true));
  controller.RemoveSuggestion(0);
  EXPECT_EQ(controller.GetSuggestions().size(), 1u);
  EXPECT_EQ(controller.GetSuggestionFilterMatches().size(), 1u);

  controller.SetFilter(std::nullopt,
                       AutofillPopupController::FilterSource::kInputChanged);
  EXPECT_EQ(controller.GetSuggestions().size(), 2u);
  EXPECT_EQ(controller.GetSuggestionFilterMatches().size(), 0u);
}

TEST_F(AutofillPopupControllerImplTest,
       SuggestionFiltering_StaticSuggestionsAreNotFilteredOut) {
  using enum SuggestionType;

  Suggestion footer_suggestion1 = Suggestion(kSeparator);
  footer_suggestion1.filtration_policy = Suggestion::FiltrationPolicy::kStatic;
  Suggestion footer_suggestion2 = Suggestion(kUndo);
  footer_suggestion2.filtration_policy = Suggestion::FiltrationPolicy::kStatic;

  AutofillPopupController& controller =
      client().suggestion_controller(manager());
  ShowSuggestions(manager(), {
                                 Suggestion(u"abc", kAddressEntry),
                                 Suggestion(u"abx", kAddressEntry),
                                 std::move(footer_suggestion1),
                                 std::move(footer_suggestion2),
                             });

  controller.SetFilter(AutofillPopupController::StringFilter(u"ab"),
                       AutofillPopupController::FilterSource::kInputChanged);
  EXPECT_EQ(controller.GetSuggestions().size(), 4u);
  EXPECT_THAT(controller.GetSuggestions(),
              ElementsAre(Field(&Suggestion::type, kAddressEntry),
                          Field(&Suggestion::type, kAddressEntry),
                          Field(&Suggestion::type, kSeparator),
                          Field(&Suggestion::type, kUndo)));
  EXPECT_THAT(
      controller.GetSuggestionFilterMatches(),
      ElementsAre(std::optional<AutofillPopupController::SuggestionFilterMatch>(
                      AutofillPopupController::SuggestionFilterMatch{
                          .main_text_match = gfx::Range(0, 2),
                      }),
                  std::optional<AutofillPopupController::SuggestionFilterMatch>(
                      AutofillPopupController::SuggestionFilterMatch{
                          .main_text_match = gfx::Range(0, 2),
                      }),
                  std::nullopt, std::nullopt));

  controller.SetFilter(AutofillPopupController::StringFilter(u"abc"),
                       AutofillPopupController::FilterSource::kInputChanged);
  EXPECT_EQ(controller.GetSuggestions().size(), 3u);
  EXPECT_THAT(controller.GetSuggestions(),
              ElementsAre(Field(&Suggestion::type, kAddressEntry),
                          Field(&Suggestion::type, kSeparator),
                          Field(&Suggestion::type, kUndo)));
  EXPECT_THAT(
      controller.GetSuggestionFilterMatches(),
      ElementsAre(std::optional<AutofillPopupController::SuggestionFilterMatch>(
                      AutofillPopupController::SuggestionFilterMatch{
                          .main_text_match = gfx::Range(0, 3),
                      }),
                  std::nullopt, std::nullopt));

  controller.SetFilter(AutofillPopupController::StringFilter(u"abcdef"),
                       AutofillPopupController::FilterSource::kInputChanged);
  EXPECT_EQ(controller.GetSuggestions().size(), 2u);
  EXPECT_THAT(controller.GetSuggestions(),
              ElementsAre(Field(&Suggestion::type, kSeparator),
                          Field(&Suggestion::type, kUndo)));
  EXPECT_THAT(controller.GetSuggestionFilterMatches(),
              ElementsAre(std::nullopt, std::nullopt));
}

TEST_F(AutofillPopupControllerImplTest,
       SuggestionFiltering_SuggestionsAreFilteredByTabIndex) {
  Suggestion pay_later_tab_suggestion = Suggestion(SuggestionType::kBnplEntry);
  pay_later_tab_suggestion.tab_index = kPayLaterSuggestionTabIndex;
  Suggestion pay_later_tab_footer = Suggestion(SuggestionType::kBnplFootnote);
  pay_later_tab_footer.tab_index = kPayLaterSuggestionTabIndex;

  AutofillPopupController& controller =
      client().suggestion_controller(manager());
  ShowSuggestions(manager(), {
                                 Suggestion(SuggestionType::kCreditCardEntry),
                                 std::move(pay_later_tab_suggestion),
                                 std::move(pay_later_tab_footer),
                             });

  ASSERT_EQ(controller.GetSuggestions().size(), 3u);

  controller.SetFilter(kDefaultSuggestionTabIndex,
                       AutofillPopupController::FilterSource::kTabSelected);
  EXPECT_EQ(controller.GetSuggestions().size(), 1u);
  EXPECT_THAT(
      controller.GetSuggestions(),
      ElementsAre(Field(&Suggestion::type, SuggestionType::kCreditCardEntry)));
  EXPECT_THAT(controller.GetSuggestionFilterMatches(),
              ElementsAre(std::nullopt));

  controller.SetFilter(kPayLaterSuggestionTabIndex,
                       AutofillPopupController::FilterSource::kTabSelected);
  EXPECT_EQ(controller.GetSuggestions().size(), 2u);
  EXPECT_THAT(
      controller.GetSuggestions(),
      ElementsAre(Field(&Suggestion::type, SuggestionType::kBnplEntry),
                  Field(&Suggestion::type, SuggestionType::kBnplFootnote)));
  EXPECT_THAT(controller.GetSuggestionFilterMatches(),
              ElementsAre(std::nullopt, std::nullopt));
}

TEST_F(AutofillPopupControllerImplTest,
       ClearState_HidesAndClearsViewIfTabStateChanges) {
  ShowSuggestions(manager(), {SuggestionType::kCreditCardEntry});

  AutofillPopupController& controller =
      client().suggestion_controller(manager());
  EXPECT_TRUE(
      test_api(static_cast<AutofillPopupControllerImpl&>(controller)).view());

  // Calling ClearState with matching non-tabbed popup does not clear `view_`.
  test_api(static_cast<AutofillPopupControllerImpl&>(controller)).ClearState();
  EXPECT_TRUE(
      test_api(static_cast<AutofillPopupControllerImpl&>(controller)).view());

  // Calling ClearState with mismatching tabbed popup clears `view_`.
  test_api(static_cast<AutofillPopupControllerImpl&>(controller))
      .SetShowTabbedPopup(true);
  test_api(static_cast<AutofillPopupControllerImpl&>(controller)).ClearState();
  EXPECT_FALSE(
      test_api(static_cast<AutofillPopupControllerImpl&>(controller)).view());
}

// Tests that regenerating the view after a tabbed state change closes the open
// sub-popup explicitly instead of relying on the parent widget.
TEST_F(AutofillPopupControllerImplTest,
       ClearState_HidesSubPopupIfTabStateChanges) {
  ON_CALL(*client().sub_popup_view(), Show).WillByDefault(Return(true));
  ShowSuggestions(manager(), {SuggestionType::kCreditCardEntry});
  AutofillSuggestionControllerForTest& controller =
      client().suggestion_controller(manager());
  base::WeakPtr<AutofillSuggestionController> sub_controller =
      controller.OpenSubPopup({0, 0, 10, 10},
                              {Suggestion(SuggestionType::kCreditCardEntry)},
                              AutoselectFirstSuggestion(false));
  ASSERT_TRUE(sub_controller);

  EXPECT_CALL(*client().sub_popup_view(), Hide);
  test_api(controller).SetShowTabbedPopup(true);
  test_api(controller).ClearState();
  EXPECT_FALSE(sub_controller);
}

// Tests that `GetOrCreate()` returns null when recycling closes a sub-popup
// that re-entrantly hides the parent controller.
TEST_F(AutofillPopupControllerImplTest,
       RecycleReturnsNullIfClosingSubPopupHidesParent) {
  ON_CALL(*client().sub_popup_view(), Show).WillByDefault(Return(true));
  ShowSuggestions(manager(), {SuggestionType::kCreditCardEntry});
  AutofillSuggestionControllerForTest& controller =
      client().suggestion_controller(manager());
  base::WeakPtr<AutofillSuggestionController> sub_controller =
      controller.OpenSubPopup({0, 0, 10, 10},
                              {Suggestion(SuggestionType::kCreditCardEntry)},
                              AutoselectFirstSuggestion(false));
  ASSERT_TRUE(sub_controller);

  EXPECT_CALL(*client().sub_popup_view(), Hide).WillOnce([&controller] {
    controller.Hide(SuggestionHidingReason::kUserAborted);
  });
  base::WeakPtr<AutofillSuggestionController> recycled =
      AutofillSuggestionController::GetOrCreate(
          controller.GetWeakPtr(),
          manager().external_delegate().GetWeakPtrForTest(), web_contents(),
          PopupControllerCommon(
              FormGlobalId(controller.GetAnchorFrameToken(), FormRendererId()),
              FieldGlobalId(controller.GetAnchorFrameToken(),
                            FieldRendererId()),
              gfx::RectF(), base::i18n::UNKNOWN_DIRECTION,
              PopupAnchorType::kField, /*show_tabbed_popup=*/true),
          /*form_control_ax_id=*/0, controller.GetSuggestionTriggerSource());
  EXPECT_FALSE(sub_controller);
  EXPECT_FALSE(recycled);
}

TEST_F(AutofillPopupControllerImplTest,
       SuggestionFiltering_HasFilteredOutSuggestions) {
  using enum SuggestionType;

  AutofillPopupController& controller =
      client().suggestion_controller(manager());
  ShowSuggestions(manager(), {
                                 Suggestion(u"abcd", kAddressEntry),
                                 Suggestion(u"abxy", kAddressEntry),
                             });

  controller.SetFilter(AutofillPopupController::StringFilter(u"ab"),
                       AutofillPopupController::FilterSource::kInputChanged);
  EXPECT_FALSE(controller.HasFilteredOutSuggestions());

  controller.SetFilter(AutofillPopupController::StringFilter(u"abc"),
                       AutofillPopupController::FilterSource::kInputChanged);
  EXPECT_TRUE(controller.HasFilteredOutSuggestions());
}

TEST_F(AutofillPopupControllerImplTest,
       SuggestionFiltering_ShouldShowNoSuggestionsMessage) {
  using enum SuggestionType;

  Suggestion footer_suggestion(kAllSavedPasswordsEntry);
  footer_suggestion.filtration_policy = Suggestion::FiltrationPolicy::kStatic;

  AutofillPopupController& controller =
      client().suggestion_controller(manager());
  ShowSuggestions(manager(),
                  {Suggestion(u"user@example.com", kPasswordEntry),
                   std::move(footer_suggestion)},
                  AutofillSuggestionTriggerSource::kManualFallbackPasswords);

  const AutofillPopupView::SearchBarConfig config_with_message{
      .placeholder = u"Search", .no_results_message = u"No results"};
  const AutofillPopupView::SearchBarConfig config_without_message{
      .placeholder = u"Search", .no_results_message = u""};

  // No filter applied yet.
  EXPECT_FALSE(controller.ShouldShowNoSuggestionsMessage(config_with_message));

  // Filter matches the password entry.
  controller.SetFilter(AutofillPopupController::StringFilter(u"user"),
                       AutofillPopupController::FilterSource::kInputChanged);
  EXPECT_FALSE(controller.ShouldShowNoSuggestionsMessage(config_with_message));

  // Filter hides all non-static suggestions, leaving only the static footer.
  controller.SetFilter(AutofillPopupController::StringFilter(u"nomatch"),
                       AutofillPopupController::FilterSource::kInputChanged);
  EXPECT_FALSE(controller.ShouldShowNoSuggestionsMessage(std::nullopt));
  EXPECT_FALSE(
      controller.ShouldShowNoSuggestionsMessage(config_without_message));
  EXPECT_TRUE(controller.ShouldShowNoSuggestionsMessage(config_with_message));
}

TEST_F(
    AutofillPopupControllerImplTest,
    SuggestionFiltering_PresentOnlyWithoutFilterSuggestionsAlwaysFilteredOut) {
  using enum SuggestionType;
  Suggestion suggestion1 = Suggestion(u"abcd", kAddressEntry);
  Suggestion suggestion2 = Suggestion(u"abcd", kAddressEntry);
  suggestion2.filtration_policy =
      Suggestion::FiltrationPolicy::kPresentOnlyWithoutFilter;

  AutofillPopupController& controller =
      client().suggestion_controller(manager());
  ShowSuggestions(manager(), {std::move(suggestion1), std::move(suggestion2)});

  ASSERT_EQ(controller.GetSuggestions().size(), 2u);

  controller.SetFilter(AutofillPopupController::StringFilter(u"ab"),
                       AutofillPopupController::FilterSource::kInputChanged);
  EXPECT_EQ(controller.GetSuggestions().size(), 1u);
}

TEST_F(AutofillPopupControllerImplTest,
       SuggestionFiltering_NonEmptyFilterStatusIsPassedToDelegateOnAccepting) {
  AutofillPopupController& controller =
      client().suggestion_controller(manager());
  test_api(static_cast<AutofillPopupControllerImpl&>(controller))
      .DisableThreshold(true);
  ShowSuggestions(manager(),
                  {Suggestion(u"main_text", SuggestionType::kAddressEntry)});

  EXPECT_CALL(
      manager().external_delegate(),
      DidAcceptSuggestion(_,
                          EqualsSuggestionMetadata(
                              {.multi_index = {0}, .from_search_result = true}),
                          _, _));

  controller.SetFilter(AutofillPopupController::StringFilter(u"main_text"),
                       AutofillPopupController::FilterSource::kInputChanged);
  controller.AcceptSuggestion(
      /*index=*/0, AutofillMetrics::SuggestionAcceptedMethod::kMouse,
      /*was_obscured=*/false);
}

TEST_F(AutofillPopupControllerImplTest, RemoveSuggestion) {
  ShowSuggestions(manager(),
                  {SuggestionType::kAddressEntry, SuggestionType::kAddressEntry,
                   SuggestionType::kManageAddress});

  // Generate a popup, so it can be hidden later. It doesn't matter what the
  // external_delegate thinks is being shown in the process, since we are just
  // testing the popup here.
  test::GenerateTestAutofillPopup(&manager().external_delegate());
  EXPECT_CALL(
      manager().external_delegate(),
      RemoveSuggestion(Field(&Suggestion::type, SuggestionType::kAddressEntry)))
      .WillRepeatedly(Return(true));

  // Remove the first entry. The popup should be redrawn since its size has
  // changed.
  EXPECT_CALL(*client().popup_view(),
              OnSuggestionsChanged(/*prefer_prev_arrow_side=*/false));
  EXPECT_TRUE(client().suggestion_controller(manager()).RemoveSuggestion(0));
  Mock::VerifyAndClearExpectations(client().popup_view());

  // Remove the next entry. The popup should then be hidden since there are
  // no Autofill entries left.
  EXPECT_CALL(client().suggestion_controller(manager()),
              Hide(SuggestionHidingReason::kNoSuggestions));
  EXPECT_TRUE(client().suggestion_controller(manager()).RemoveSuggestion(0));
}

TEST_F(AutofillPopupControllerImplTest,
       RemoveAutocompleteSuggestion_AnnounceText) {
  ShowSuggestions(manager(), {Suggestion(u"main text",
                                         SuggestionType::kAutocompleteEntry)});
  test::GenerateTestAutofillPopup(&manager().external_delegate());

  EXPECT_CALL(manager().external_delegate(),
              RemoveSuggestion(
                  Field(&Suggestion::type, SuggestionType::kAutocompleteEntry)))
      .WillOnce(Return(true));
  EXPECT_CALL(*client().popup_view(),
              AxAnnounce(Eq(u"Entry main text has been deleted")));
  EXPECT_TRUE(client().suggestion_controller(manager()).RemoveSuggestion(0));
}

TEST_F(AutofillPopupControllerImplTest,
       RemoveAutocompleteSuggestion_NoMetricsEmittedOnFail) {
  base::HistogramTester histogram_tester;
  ShowSuggestions(manager(), {SuggestionType::kAutocompleteEntry});
  test::GenerateTestAutofillPopup(&manager().external_delegate());
  EXPECT_CALL(manager().external_delegate(),
              RemoveSuggestion(
                  Field(&Suggestion::type, SuggestionType::kAutocompleteEntry)))
      .WillOnce(Return(false));

  EXPECT_FALSE(client().suggestion_controller(manager()).RemoveSuggestion(0));
  histogram_tester.ExpectUniqueSample(
      "Autocomplete.Events3",
      AutofillMetrics::AutocompleteEvent::AUTOCOMPLETE_SUGGESTION_DELETED, 0);
}

TEST_F(AutofillPopupControllerImplTest,
       RemoveAutocompleteSuggestion_MetricsEmittedOnSuccess) {
  base::HistogramTester histogram_tester;
  ShowSuggestions(manager(), {SuggestionType::kAutocompleteEntry});
  test::GenerateTestAutofillPopup(&manager().external_delegate());
  EXPECT_CALL(manager().external_delegate(),
              RemoveSuggestion(
                  Field(&Suggestion::type, SuggestionType::kAutocompleteEntry)))
      .WillOnce(Return(true));

  EXPECT_TRUE(client().suggestion_controller(manager()).RemoveSuggestion(0));
  histogram_tester.ExpectUniqueSample(
      "Autocomplete.Events3",
      AutofillMetrics::AutocompleteEvent::AUTOCOMPLETE_SUGGESTION_DELETED, 1);
  // Also no autofill metrics are emitted.
  histogram_tester.ExpectUniqueSample("Autofill.ProfileDeleted.Popup.Total", 1,
                                      0);
  histogram_tester.ExpectUniqueSample(
      "Autofill.ProfileDeleted.KeyboardAccessory.Total", 1, 0);
  histogram_tester.ExpectUniqueSample("Autofill.ProfileDeleted.Any.Total", 1,
                                      0);
}

// Tests that when `kAutofillLabelSensitiveAutocomplete` is enabled,
// deleting an autocomplete suggestion emits `AUTOCOMPLETE_SUGGESTION_DELETED`
// to `Autocomplete.Events3` and the corresponding matching-type histogram.
TEST_F(AutofillPopupControllerImplTest,
       RemoveAutocompleteSuggestion_LabelSensitiveMetricsEmittedOnSuccess) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      features::kAutofillLabelSensitiveAutocomplete);

  base::HistogramTester histogram_tester;
  Suggestion suggestion(u"autocomplete", SuggestionType::kAutocompleteEntry);
  suggestion.payload = AutocompleteSearchResultLabelSensitive(
      u"autocomplete", MatchingType::kLabel, /*query_name=*/u"name",
      /*query_label=*/u"label", /*count=*/1);
  ShowSuggestions(manager(), {std::move(suggestion)});
  test::GenerateTestAutofillPopup(&manager().external_delegate());
  EXPECT_CALL(manager().external_delegate(),
              RemoveSuggestion(
                  Field(&Suggestion::type, SuggestionType::kAutocompleteEntry)))
      .WillOnce(Return(true));

  EXPECT_TRUE(client().suggestion_controller(manager()).RemoveSuggestion(0));
  histogram_tester.ExpectUniqueSample(
      "Autocomplete.Events3",
      AutofillMetrics::AutocompleteEvent::AUTOCOMPLETE_SUGGESTION_DELETED, 1);
  histogram_tester.ExpectUniqueSample(
      "Autocomplete.LabelBasedSuggestions",
      AutofillMetrics::AutocompleteEvent::AUTOCOMPLETE_SUGGESTION_DELETED, 1);
  histogram_tester.ExpectTotalCount("Autocomplete.NameBasedSuggestions", 0);
  histogram_tester.ExpectTotalCount(
      "Autocomplete.BothNameAndLabelBasedSuggestions", 0);
}

TEST_F(AutofillPopupControllerImplTest,
       RemoveAddressSuggestion_NoMetricsEmittedOnFail) {
  base::HistogramTester histogram_tester;
  ShowSuggestions(manager(), {SuggestionType::kAddressEntry});
  test::GenerateTestAutofillPopup(&manager().external_delegate());
  EXPECT_CALL(
      manager().external_delegate(),
      RemoveSuggestion(Field(&Suggestion::type, SuggestionType::kAddressEntry)))
      .WillOnce(Return(false));

  EXPECT_FALSE(client().suggestion_controller(manager()).RemoveSuggestion(0));
  histogram_tester.ExpectUniqueSample("Autofill.ProfileDeleted.Popup.Total", 1,
                                      0);
  histogram_tester.ExpectUniqueSample(
      "Autofill.ProfileDeleted.KeyboardAccessory.Total", 1, 0);
  histogram_tester.ExpectUniqueSample("Autofill.ProfileDeleted.Any.Total", 1,
                                      0);
}

TEST_F(AutofillPopupControllerImplTest,
       RemoveAddressSuggestion_MetricsEmittedOnSuccess) {
  base::HistogramTester histogram_tester;

  AutofillProfile profile = AutofillProfile(AddressCountryCode("US"));
  personal_data().address_data_manager().AddProfile(profile);
  Suggestion suggestion(SuggestionType::kAddressEntry);
  suggestion.payload =
      Suggestion::AutofillProfilePayload(Suggestion::Guid(profile.guid()));
  ShowSuggestions(manager(), {suggestion});
  test::GenerateTestAutofillPopup(&manager().external_delegate());

  EXPECT_CALL(
      manager().external_delegate(),
      RemoveSuggestion(Field(&Suggestion::type, SuggestionType::kAddressEntry)))
      .WillOnce(Return(true));

  EXPECT_TRUE(client().suggestion_controller(manager()).RemoveSuggestion(0));
  histogram_tester.ExpectUniqueSample("Autofill.ProfileDeleted.Any.Total", 1,
                                      1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.ProfileDeleted.Any.LocalOrSyncable", 1, 1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.ProfileDeleted.Any.LocalOrSyncable", 1, 1);
  if constexpr (BUILDFLAG(IS_ANDROID)) {
    histogram_tester.ExpectUniqueSample("Autofill.ProfileDeleted.Popup.Total",
                                        1, 0);
    histogram_tester.ExpectUniqueSample(
        "Autofill.ProfileDeleted.Popup.LocalOrSyncable", 1, 0);
    histogram_tester.ExpectUniqueSample(
        "Autofill.ProfileDeleted.KeyboardAccessory.Total", 1, 1);
    histogram_tester.ExpectUniqueSample(
        "Autofill.ProfileDeleted.KeyboardAccessory.LocalOrSyncable", 1, 1);
  } else {
    histogram_tester.ExpectUniqueSample("Autofill.ProfileDeleted.Popup.Total",
                                        1, 1);
    histogram_tester.ExpectUniqueSample(
        "Autofill.ProfileDeleted.Popup.LocalOrSyncable", 1, 1);
    histogram_tester.ExpectUniqueSample(
        "Autofill.ProfileDeleted.KeyboardAccessory.Total", 1, 0);
    histogram_tester.ExpectUniqueSample(
        "Autofill.ProfileDeleted.KeyboardAccessory.LocalOrSyncable", 1, 0);
  }
  // No autocomplete deletion metrics are emitted.
  histogram_tester.ExpectUniqueSample(
      "Autocomplete.Events3",
      AutofillMetrics::AutocompleteEvent::AUTOCOMPLETE_SUGGESTION_DELETED, 0);
}

TEST_F(AutofillPopupControllerImplTest,
       RemoveCreditCardSuggestion_NoMetricsEmitted) {
  base::HistogramTester histogram_tester;
  ShowSuggestions(manager(), {SuggestionType::kCreditCardEntry});
  test::GenerateTestAutofillPopup(&manager().external_delegate());
  EXPECT_CALL(manager().external_delegate(),
              RemoveSuggestion(
                  Field(&Suggestion::type, SuggestionType::kCreditCardEntry)))
      .WillOnce(Return(true));

  EXPECT_TRUE(client().suggestion_controller(manager()).RemoveSuggestion(0));
  histogram_tester.ExpectUniqueSample(
      "Autocomplete.Events3",
      AutofillMetrics::AutocompleteEvent::AUTOCOMPLETE_SUGGESTION_DELETED, 0);
  histogram_tester.ExpectUniqueSample("Autofill.ProfileDeleted.Popup.Total", 1,
                                      0);
  histogram_tester.ExpectUniqueSample(
      "Autofill.ProfileDeleted.KeyboardAccessory.Total", 1, 0);
  histogram_tester.ExpectUniqueSample("Autofill.ProfileDeleted.Any.Total", 1,
                                      0);
}

TEST_F(AutofillPopupControllerImplTest, UnselectingClearsPreview) {
  EXPECT_CALL(manager().external_delegate(), ClearPreviewedForm());
  client().suggestion_controller(manager()).UnselectSuggestion();
}

// Tests that hiding the popup before `Show()` succeeds does not ask the
// delegate to clear the previewed form or notify it that suggestions hid.
TEST_F(AutofillPopupControllerImplTest, HidingBeforeShowDoesNotNotifyDelegate) {
  EXPECT_CALL(manager().external_delegate(), ClearPreviewedForm()).Times(0);
  EXPECT_CALL(manager().external_delegate(), OnSuggestionsHidden).Times(0);
  client().suggestion_controller(manager()).DoHide();
}

TEST_F(AutofillPopupControllerImplTest,
       HasSuggestionsWebauthnHybridFlowStandalone) {
  ShowSuggestions(manager(),
                  {SuggestionType::kWebauthnSignInWithAnotherDevice});
  AutofillPopupControllerImpl& controller =
      static_cast<AutofillPopupControllerImpl&>(
          client().suggestion_controller(manager()));

  // kWebauthnSignInWithAnotherDevice should be classified as a standalone
  // suggestion type on Desktop, so HasEmptySuggestionContent() evaluates to
  // false!
  EXPECT_FALSE(test_api(controller).HasEmptySuggestionContent());
}

TEST_F(AutofillPopupControllerImplTest,
       HasSuggestionsSeparatorsAndNonStandaloneFootersAreNotStandalone) {
  ShowSuggestions(manager(), {SuggestionType::kSeparator,
                              SuggestionType::kAllSavedPasswordsEntry});
  AutofillPopupControllerImpl& controller =
      static_cast<AutofillPopupControllerImpl&>(
          client().suggestion_controller(manager()));

  // A list containing only a separator or a non-standalone settings footer
  // (like kAllSavedPasswordsEntry) does NOT have any standalone suggestions!
  EXPECT_TRUE(test_api(controller).HasEmptySuggestionContent());
}

#if !BUILDFLAG(IS_CHROMEOS)
class MockAutofillDriver : public ContentAutofillDriver {
 public:
  using ContentAutofillDriver::ContentAutofillDriver;

  MockAutofillDriver(MockAutofillDriver&) = delete;
  MockAutofillDriver& operator=(MockAutofillDriver&) = delete;

  ~MockAutofillDriver() override = default;
};

class AutofillPopupControllerForPopupAxTest
    : public AutofillSuggestionControllerForTest {
 public:
  using AutofillSuggestionControllerForTest::
      AutofillSuggestionControllerForTest;

  using AutofillSuggestionControllerForTest::FireControlsChangedEvent;
  MOCK_METHOD(ui::AXPlatformNode*,
              GetRootAXPlatformNodeForWebContents,
              (),
              (override));
};

class MockAxTreeManager : public ui::AXTreeManager {
 public:
  MockAxTreeManager() = default;
  MockAxTreeManager(MockAxTreeManager&) = delete;
  MockAxTreeManager& operator=(MockAxTreeManager&) = delete;
  ~MockAxTreeManager() override = default;

  MOCK_METHOD(ui::AXTreeID, GetParentTreeID, (), (const, override));
  MOCK_METHOD(ui::AXNode*, GetParentNodeFromParentTree, (), (const, override));
};

class MockAxPlatformNodeDelegate : public ui::AXPlatformNodeDelegate {
 public:
  MockAxPlatformNodeDelegate() = default;
  MockAxPlatformNodeDelegate(MockAxPlatformNodeDelegate&) = delete;
  MockAxPlatformNodeDelegate& operator=(MockAxPlatformNodeDelegate&) = delete;
  ~MockAxPlatformNodeDelegate() override = default;

  MOCK_METHOD(ui::AXPlatformNode*, GetFromNodeID, (int32_t id), (override));
  MOCK_METHOD(ui::AXPlatformNode*,
              GetFromTreeIDAndNodeID,
              (const ui::AXTreeID& tree_id, int32_t id),
              (override));
  const ui::AXTreeData& GetTreeData() const override { return tree_data_; }
  ui::AXTreeData& tree_data() { return tree_data_; }

 private:
  ui::AXTreeData tree_data_;
};

class MockAxPlatformNode : public ui::AXPlatformNodeBase {
 public:
  MockAxPlatformNode() = default;
  MockAxPlatformNode(MockAxPlatformNode&) = delete;
  MockAxPlatformNode& operator=(MockAxPlatformNode&) = delete;
  ~MockAxPlatformNode() override = default;

  MOCK_METHOD(bool, IsDestroyed, (), (const, override));
  MOCK_METHOD(ui::AXPlatformNodeDelegate*, GetDelegate, (), (const, override));
};

using AutofillPopupControllerImplTestAccessibilityBase =
    AutofillSuggestionControllerTestBase<
        TestAutofillPopupControllerAutofillClient<
            NiceMock<AutofillPopupControllerForPopupAxTest>>,
        NiceMock<MockAutofillDriver>>;
class AutofillPopupControllerImplTestAccessibility
    : public AutofillPopupControllerImplTestAccessibilityBase {
 public:
  static constexpr int kAxUniqueId = 123;

  AutofillPopupControllerImplTestAccessibility()
      : accessibility_mode_override_(ui::AXMode::kExtendedProperties) {}
  AutofillPopupControllerImplTestAccessibility(
      AutofillPopupControllerImplTestAccessibility&) = delete;
  AutofillPopupControllerImplTestAccessibility& operator=(
      AutofillPopupControllerImplTestAccessibility&) = delete;
  ~AutofillPopupControllerImplTestAccessibility() override = default;

  void SetUp() override {
    AutofillPopupControllerImplTestAccessibilityBase::SetUp();

    ON_CALL(client().suggestion_controller(manager()),
            GetRootAXPlatformNodeForWebContents)
        .WillByDefault(Return(&mock_ax_platform_node_));
    ON_CALL(mock_ax_platform_node_, IsDestroyed).WillByDefault(Return(false));
    ON_CALL(mock_ax_platform_node_, GetDelegate)
        .WillByDefault(Return(&mock_ax_platform_node_delegate_));
    mock_ax_platform_node_delegate_.tree_data().focused_tree_id = test_tree_id_;
    ON_CALL(*client().popup_view(), GetAxUniqueId)
        .WillByDefault(Return(std::optional<int32_t>(kAxUniqueId)));
    ON_CALL(mock_ax_platform_node_delegate_, GetFromTreeIDAndNodeID)
        .WillByDefault(Return(&mock_ax_platform_node_));
  }

  void TearDown() override {
    // This needs to bo reset explicit because having the mode set to
    // `kExtendedProperties` causes mocked functions to get called  with
    // `mock_ax_platform_node_delegate` after it has been destroyed.
    accessibility_mode_override_.ResetMode();
    AutofillPopupControllerImplTestAccessibilityBase::TearDown();
  }

 protected:
  content::ScopedAccessibilityModeOverride accessibility_mode_override_;
  NiceMock<MockAxPlatformNodeDelegate> mock_ax_platform_node_delegate_;
  NiceMock<MockAxPlatformNode> mock_ax_platform_node_;
  ui::AXTreeID test_tree_id_ = ui::AXTreeID::CreateNewAXTreeID();
};

// Test for successfully firing controls changed event for popup show/hide.
TEST_F(AutofillPopupControllerImplTestAccessibility,
       FireControlsChangedEventDuringShowAndHide) {
  ShowSuggestions(manager(), {SuggestionType::kAddressEntry});
  // Manually fire the event for popup show since setting the test view results
  // in the fire controls changed event not being sent.
  client().suggestion_controller(manager()).FireControlsChangedEvent(true);
  EXPECT_EQ(kAxUniqueId,
            ui::AXPlatform::GetInstance().GetActivePopupAxUniqueId());

  client().suggestion_controller(manager()).DoHide();
  EXPECT_EQ(std::nullopt,
            ui::AXPlatform::GetInstance().GetActivePopupAxUniqueId());
}

// Test for attempting to fire controls changed event when ax tree manager
// fails to retrieve the ax platform node associated with the popup.
// No event is fired and global active popup ax unique id is not set.
TEST_F(AutofillPopupControllerImplTestAccessibility,
       FireControlsChangedEventNoAxPlatformNode) {
  EXPECT_CALL(mock_ax_platform_node_delegate_, GetFromTreeIDAndNodeID)
      .WillOnce(Return(nullptr));

  ShowSuggestions(manager(), {SuggestionType::kAddressEntry});
  // Manually fire the event for popup show since setting the test view results
  // in the fire controls changed event not being sent.
  client().suggestion_controller(manager()).FireControlsChangedEvent(true);
  EXPECT_EQ(std::nullopt,
            ui::AXPlatform::GetInstance().GetActivePopupAxUniqueId());
}

// Test for attempting to fire controls changed event when failing to retrieve
// the autofill popup's ax unique id. No event is fired and the global active
// popup ax unique id is not set.
TEST_F(AutofillPopupControllerImplTestAccessibility,
       FireControlsChangedEventNoPopupAxUniqueId) {
  EXPECT_CALL(*client().popup_view(), GetAxUniqueId)
      .WillOnce(Return(std::nullopt));

  ShowSuggestions(manager(), {SuggestionType::kAddressEntry});
  // Manually fire the event for popup show since setting the test view results
  // in the fire controls changed event not being sent.
  client().suggestion_controller(manager()).FireControlsChangedEvent(true);
  EXPECT_EQ(std::nullopt,
            ui::AXPlatform::GetInstance().GetActivePopupAxUniqueId());
}

// Test for attempting to fire controls changed event on hide when ax tree
// manager fails to retrieve the ax platform node associated with the popup.
// The global active popup ax unique id should still be cleared.
TEST_F(AutofillPopupControllerImplTestAccessibility,
       FireControlsChangedEventHideClearsActivePopupAxUniqueId) {
  ShowSuggestions(manager(), {SuggestionType::kAddressEntry});
  client().suggestion_controller(manager()).FireControlsChangedEvent(true);
  EXPECT_EQ(ui::AXPlatform::GetInstance().GetActivePopupAxUniqueId(),
            kAxUniqueId);

  // Simulate failure to retrieve the target node on hide.
  EXPECT_CALL(mock_ax_platform_node_delegate_, GetFromTreeIDAndNodeID)
      .WillOnce(Return(nullptr));

  client().suggestion_controller(manager()).DoHide();
  EXPECT_EQ(ui::AXPlatform::GetInstance().GetActivePopupAxUniqueId(),
            std::nullopt);
}

// Test for attempting to fire controls changed event when focused tree ID is
// unknown.
TEST_F(AutofillPopupControllerImplTestAccessibility,
       FireControlsChangedEventUnknownTreeId) {
  mock_ax_platform_node_delegate_.tree_data().focused_tree_id =
      ui::AXTreeIDUnknown();
  ShowSuggestions(manager(), {SuggestionType::kAddressEntry});
  client().suggestion_controller(manager()).FireControlsChangedEvent(true);
  EXPECT_EQ(ui::AXPlatform::GetInstance().GetActivePopupAxUniqueId(),
            std::nullopt);
}
#endif

}  // namespace
}  // namespace autofill
