// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/omnibox/ui/popup/omnibox_popup_view_controller.h"

#import "base/apple/foundation_util.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/task_environment.h"
#import "ios/chrome/browser/omnibox/model/suggestions/autocomplete_suggestion_group_impl.h"
#import "ios/chrome/browser/omnibox/public/omnibox_ui_features.h"
#import "ios/chrome/browser/omnibox/ui/popup/omnibox_popup_consumer.h"
#import "ios/chrome/browser/omnibox/ui/popup/omnibox_popup_mutator.h"
#import "ios/chrome/browser/omnibox/ui/popup/omnibox_popup_touch_down_gesture_recognizer.h"
#import "ios/chrome/browser/shared/ui/util/layout_guide_names.h"
#import "ios/chrome/browser/shared/ui/util/util_swift.h"
#import "ios/chrome/common/ui/colors/semantic_color_names.h"
#import "ios/chrome/test/app/uikit_test_util.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

@interface OmniboxPopupViewController (Testing)
- (UIView*)tableView:(UITableView*)tableView
    viewForHeaderInSection:(NSInteger)section;
@end

namespace {

class OmniboxPopupViewControllerTest : public PlatformTest {
 protected:
  void ExpectPreviewSuggestion(id suggestion, BOOL is_first_update) {
    [[mutator_ expect] previewSuggestion:suggestion
                           isFirstUpdate:is_first_update];
  }
  BOOL PerformKeyboardAction(OmniboxKeyboardAction keyboardAction) {
    BOOL canPerform =
        [popup_view_controller_ canPerformKeyboardAction:keyboardAction];
    if (canPerform) {
      [popup_view_controller_ performKeyboardAction:keyboardAction];
    }
    return canPerform;
  }

  BOOL MoveHighlightUp() {
    return PerformKeyboardAction(OmniboxKeyboardAction::kUpArrow);
  }

  BOOL MoveHighlightDown() {
    return PerformKeyboardAction(OmniboxKeyboardAction::kDownArrow);
  }

  NSArray<id<AutocompleteSuggestion>>* GenerateMockSuggestions(
      NSUInteger nb_suggestions) {
    NSMutableArray<id<AutocompleteSuggestion>>* array =
        [[NSMutableArray alloc] initWithCapacity:nb_suggestions];
    for (NSUInteger i = 0; i < nb_suggestions; ++i) {
      id<AutocompleteSuggestion> mockSuggestion =
          OCMProtocolMock(@protocol(AutocompleteSuggestion));
      [mocks_ addObject:mockSuggestion];
      NSString* suggestionText =
          [NSString stringWithFormat:@"Suggestion %ld", i];
      OCMStub([mockSuggestion text])
          .andReturn(
              [[NSAttributedString alloc] initWithString:suggestionText]);
      [array addObject:mockSuggestion];
    }
    return array;
  }

  void SetUp() override {
    PlatformTest::SetUp();
    mutator_ = [OCMockObject mockForProtocol:@protocol(OmniboxPopupMutator)];
    popup_view_controller_ = [[OmniboxPopupViewController alloc]
        initWithPresentationContext:OmniboxPresentationContext::kLocationBar];
    popup_view_controller_.mutator = mutator_;
    // Force view initialisation since this view controller is never added into
    // the hierarchy in this unit test.
    [popup_view_controller_ view];

    first_suggestion_group_ = [AutocompleteSuggestionGroupImpl
        groupWithTitle:@""
           suggestions:GenerateMockSuggestions(5u)
                  type:SuggestionGroupType::kUnspecifiedSuggestionGroup];
    second_suggestion_group_ = [AutocompleteSuggestionGroupImpl
        groupWithTitle:@""
           suggestions:GenerateMockSuggestions(10u)
                  type:SuggestionGroupType::kUnspecifiedSuggestionGroup];
    suggestion_groups_ = @[ first_suggestion_group_, second_suggestion_group_ ];
  }

  void TearDown() override {
    for (id mock in mocks_) {
      EXPECT_OCMOCK_VERIFY(mock);
    }
    EXPECT_OCMOCK_VERIFY(mutator_);
    PlatformTest::TearDown();
  }

  // Message loop for the main test thread.
  base::test::SingleThreadTaskEnvironment environment_;

  OCMockObject<OmniboxPopupMutator>* mutator_;
  OmniboxPopupViewController* popup_view_controller_;
  NSMutableArray<id<AutocompleteSuggestion>>* mocks_ =
      [NSMutableArray arrayWithCapacity:0u];

  id<AutocompleteSuggestionGroup> first_suggestion_group_;
  id<AutocompleteSuggestionGroup> second_suggestion_group_;
  NSArray<id<AutocompleteSuggestionGroup>>* suggestion_groups_;
};

// Tests that the first suggestion of the preselected group is highlighted on
// down arrow.
TEST_F(OmniboxPopupViewControllerTest,
       HighlightFirstSuggestionOfPreselectedGroup) {
  for (NSUInteger preselectedGroupIndex = 0;
       preselectedGroupIndex < suggestion_groups_.count;
       ++preselectedGroupIndex) {
    // Expect first suggestion of preselected group to be previewed.
    ExpectPreviewSuggestion(
        suggestion_groups_[preselectedGroupIndex].suggestions[0], YES);
    [popup_view_controller_ updateMatches:suggestion_groups_
               preselectedMatchGroupIndex:preselectedGroupIndex];
    EXPECT_OCMOCK_VERIFY(mutator_);

    // Expect first suggestion of the preselected group to be highlighted on
    // down arrow.
    ExpectPreviewSuggestion(
        suggestion_groups_[preselectedGroupIndex].suggestions[0], NO);
    EXPECT_TRUE(MoveHighlightDown());
    EXPECT_OCMOCK_VERIFY(mutator_);
  }
}

// Tests that highlighting with no suggestions do not preview any suggestions
// and does not crash.
TEST_F(OmniboxPopupViewControllerTest, UpDownArrowWithZeroMatches) {
  // Expect nil for preview suggestion.
  ExpectPreviewSuggestion(nil, YES);
  [popup_view_controller_ updateMatches:@[] preselectedMatchGroupIndex:0];
  EXPECT_OCMOCK_VERIFY(mutator_);

  [[[mutator_ reject] ignoringNonObjectArgs] previewSuggestion:OCMOCK_ANY
                                                 isFirstUpdate:NO];

  // Up arrow key with zero suggestions should do nothing.
  EXPECT_TRUE(MoveHighlightUp());

  // Down arrow key with zero suggestions should do nothing.
  EXPECT_TRUE(MoveHighlightDown());
}

// Tests highlighting suggestions with one group of suggestions.
TEST_F(OmniboxPopupViewControllerTest, UpDownArrowWithOneGroup) {
  // Open match with one group of suggestions.
  ExpectPreviewSuggestion(first_suggestion_group_.suggestions[0], YES);
  [popup_view_controller_ updateMatches:@[ first_suggestion_group_ ]
             preselectedMatchGroupIndex:0];
  EXPECT_OCMOCK_VERIFY(mutator_);

  // Up Arrow when nothing is highlighted and when no group is above preselected
  // group, does nothing.
  EXPECT_TRUE(MoveHighlightUp());

  // Down Arrow highlights the next suggestion.
  for (NSUInteger i = 0; i < first_suggestion_group_.suggestions.count; ++i) {
    ExpectPreviewSuggestion(first_suggestion_group_.suggestions[i], NO);
    EXPECT_TRUE(MoveHighlightDown());
    EXPECT_OCMOCK_VERIFY(mutator_);
  }

  // Down Arrow when the last sugggestion is highlighted continues to highlight
  // the last suggestion.
  ExpectPreviewSuggestion(
      first_suggestion_group_
          .suggestions[first_suggestion_group_.suggestions.count - 1],
      NO);
  EXPECT_TRUE(MoveHighlightDown());
  EXPECT_OCMOCK_VERIFY(mutator_);

  // Up Arrow highlights the previous suggestion.
  for (NSInteger i = first_suggestion_group_.suggestions.count - 2; i >= 0;
       --i) {
    ExpectPreviewSuggestion(first_suggestion_group_.suggestions[i], NO);
    EXPECT_TRUE(MoveHighlightUp());
    EXPECT_OCMOCK_VERIFY(mutator_);
  }

  // Up Arrow when the first sugggestion is highlighted continues to highlight
  // the first suggestion.
  ExpectPreviewSuggestion(first_suggestion_group_.suggestions[0], NO);
  EXPECT_TRUE(MoveHighlightUp());
  EXPECT_OCMOCK_VERIFY(mutator_);
}

// Tests highlighting with two groups of suggestions.
TEST_F(OmniboxPopupViewControllerTest, UpDownArrowGroupSwitch) {
  // Open match with two groups of suggestions, with the second group as
  // preselected group.
  ExpectPreviewSuggestion(second_suggestion_group_.suggestions[0], YES);
  [popup_view_controller_ updateMatches:suggestion_groups_
             preselectedMatchGroupIndex:1];
  EXPECT_OCMOCK_VERIFY(mutator_);

  // Up Arrow when nothing is highlighted and with a group above the preselected
  // group, highlights the last suggestion of the group above.
  ExpectPreviewSuggestion(
      first_suggestion_group_
          .suggestions[first_suggestion_group_.suggestions.count - 1],
      NO);
  EXPECT_TRUE(MoveHighlightUp());
  EXPECT_OCMOCK_VERIFY(mutator_);

  // Down Arrow when the last suggestion of the first group is highlighted,
  // highlights the first suggestion of the second group.
  ExpectPreviewSuggestion(second_suggestion_group_.suggestions[0], NO);
  EXPECT_TRUE(MoveHighlightDown());
  EXPECT_OCMOCK_VERIFY(mutator_);

  // Up Arrow when the first suggestion of the second group is highlighted,
  // highlights the last suggestion of the first group.
  ExpectPreviewSuggestion(
      first_suggestion_group_
          .suggestions[first_suggestion_group_.suggestions.count - 1],
      NO);
  EXPECT_TRUE(MoveHighlightUp());
  EXPECT_OCMOCK_VERIFY(mutator_);
}

// Tests Return key interaction when a suggestion is highlighted and when no
// suggestions are highlighted.
TEST_F(OmniboxPopupViewControllerTest, ReturnHighlightedSuggestion) {
  // Open match with two groups of suggestions, with the second group as
  // preselected group.
  ExpectPreviewSuggestion(first_suggestion_group_.suggestions[0], YES);
  [popup_view_controller_ updateMatches:suggestion_groups_
             preselectedMatchGroupIndex:0];
  EXPECT_OCMOCK_VERIFY(mutator_);

  // Pressing return key when no suggestion is highlighted.
  EXPECT_FALSE([popup_view_controller_
      canPerformKeyboardAction:OmniboxKeyboardAction::kReturnKey]);

  // Select first suggestion with down arrow.
  ExpectPreviewSuggestion(first_suggestion_group_.suggestions[0], NO);
  EXPECT_TRUE(MoveHighlightDown());
  EXPECT_OCMOCK_VERIFY(mutator_);

  // Pressing return key when a suggestion is highlighted call the
  // mutator.
  [[mutator_ expect] selectSuggestion:first_suggestion_group_.suggestions[0]
                                inRow:0];
  EXPECT_TRUE([popup_view_controller_
      canPerformKeyboardAction:OmniboxKeyboardAction::kReturnKey]);
  [popup_view_controller_
      performKeyboardAction:OmniboxKeyboardAction::kReturnKey];
  EXPECT_OCMOCK_VERIFY(mutator_);
}
// Tests that the section header view is configured with the custom
// `kTextSecondaryColor` text color.
TEST_F(OmniboxPopupViewControllerTest, HeaderViewColor) {
  id<AutocompleteSuggestionGroup> groupWithTitle =
      [AutocompleteSuggestionGroupImpl
          groupWithTitle:@"Test Section Header"
             suggestions:GenerateMockSuggestions(1u)
                    type:SuggestionGroupType::kUnspecifiedSuggestionGroup];

  ExpectPreviewSuggestion(groupWithTitle.suggestions[0], YES);
  [popup_view_controller_ updateMatches:@[ groupWithTitle ]
             preselectedMatchGroupIndex:0];
  EXPECT_OCMOCK_VERIFY(mutator_);

  UITableView* tableView = chrome_test_util::FindViewByClass<UITableView>(
      popup_view_controller_.view);
  UIView* headerView = [popup_view_controller_ tableView:tableView
                                  viewForHeaderInSection:0];

  EXPECT_TRUE([headerView isKindOfClass:[UITableViewHeaderFooterView class]]);
  UITableViewHeaderFooterView* header =
      (UITableViewHeaderFooterView*)headerView;

  UIListContentConfiguration* configuration =
      (UIListContentConfiguration*)header.contentConfiguration;
  EXPECT_NSEQ(@"Test Section Header", configuration.text);
  EXPECT_NSEQ([UIColor colorNamed:kTextSecondaryColor],
              configuration.textProperties.color);
}

// Tests that the section header leading margin aligns to `kTopOmniboxGuide` in
// popout layout without installing a `FrameLayoutGuide` on the popup view.
TEST_F(OmniboxPopupViewControllerTest,
       HeaderLeadingMarginQueriesOmniboxFrameWithoutLayoutGuide) {
  UIWindow* window = [[UIWindow alloc]
      initWithWindowScene:chrome_test_util::GetAnyWindowScene()];
  window.frame = CGRectMake(0, 0, 800, 800);

  OCMStub([mutator_ onTraitCollectionChange]);
  popup_view_controller_.traitOverrides.horizontalSizeClass =
      UIUserInterfaceSizeClassRegular;
  popup_view_controller_.traitOverrides.verticalSizeClass =
      UIUserInterfaceSizeClassRegular;
  [window addSubview:popup_view_controller_.view];
  popup_view_controller_.view.frame = CGRectMake(100, 50, 600, 500);

  LayoutGuideCenter* layout_guide_center = [[LayoutGuideCenter alloc] init];
  popup_view_controller_.layoutGuideCenter = layout_guide_center;

  // Reference an omnibox view at x = 140 in window coordinates (x = 40 in
  // popup_view_controller_.view coordinates).
  UIView* omnibox_view =
      [[UIView alloc] initWithFrame:CGRectMake(140, 10, 520, 44)];
  [window addSubview:omnibox_view];
  [layout_guide_center referenceView:omnibox_view underName:kTopOmniboxGuide];

  id<AutocompleteSuggestionGroup> group = [AutocompleteSuggestionGroupImpl
      groupWithTitle:@"Section"
         suggestions:GenerateMockSuggestions(1u)
                type:SuggestionGroupType::kUnspecifiedSuggestionGroup];
  ExpectPreviewSuggestion(group.suggestions[0], YES);
  [popup_view_controller_ updateMatches:@[ group ]
             preselectedMatchGroupIndex:0];
  EXPECT_OCMOCK_VERIFY(mutator_);

  UITableView* tableView = chrome_test_util::FindViewByClass<UITableView>(
      popup_view_controller_.view);
  UITableViewHeaderFooterView* header =
      (UITableViewHeaderFooterView*)[popup_view_controller_ tableView:tableView
                                               viewForHeaderInSection:0];
  ASSERT_TRUE([header isKindOfClass:[UITableViewHeaderFooterView class]]);
  ASSERT_NE(nil, header.configurationUpdateHandler);

  // Evaluate with a referenced omnibox view.
  header.configurationUpdateHandler(header, header.configurationState);
  UIListContentConfiguration* aligned_config =
      (UIListContentConfiguration*)header.contentConfiguration;
  const CGFloat aligned_leading =
      aligned_config.directionalLayoutMargins.leading;

  // Without a referenced omnibox view, leading margin drops by the 40pt offset.
  [layout_guide_center referenceView:nil underName:kTopOmniboxGuide];
  header.configurationUpdateHandler(header, header.configurationState);
  UIListContentConfiguration* fallback_config =
      (UIListContentConfiguration*)header.contentConfiguration;
  EXPECT_EQ(aligned_leading - 40,
            fallback_config.directionalLayoutMargins.leading);

  // Verify no `FrameLayoutGuide` was added to the popup view.
  for (UILayoutGuide* guide in popup_view_controller_.view.layoutGuides) {
    EXPECT_FALSE([guide isKindOfClass:[FrameLayoutGuide class]]);
  }
}

// Tests that no touch-down prerender recognizer is attached to the table view
// when `kOmniboxPrerenderOnTouchDown` is disabled.
TEST_F(OmniboxPopupViewControllerTest,
       TouchDownPrerenderDisabledLeavesTableViewUntouched) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kOmniboxPrerenderOnTouchDown);

  OmniboxPopupViewController* popup_view_controller =
      [[OmniboxPopupViewController alloc]
          initWithPresentationContext:OmniboxPresentationContext::kLocationBar];
  popup_view_controller.mutator = mutator_;
  [popup_view_controller view];

  UITableView* table_view = chrome_test_util::FindViewByClass<UITableView>(
      popup_view_controller.view);
  ASSERT_NE(table_view, nil);
  for (UIGestureRecognizer* recognizer in table_view.gestureRecognizers) {
    EXPECT_EQ(base::apple::ObjCCast<OmniboxPopupTouchDownGestureRecognizer>(
                  recognizer),
              nil);
  }
  EXPECT_FALSE([popup_view_controller
      respondsToSelector:@selector(tableView:didHighlightRowAtIndexPath:)]);
  [popup_view_controller disconnect];
}

// Tests that enabling `kOmniboxPrerenderOnTouchDown` attaches the touch-down
// recognizer, forwards trigger callbacks to the mutator for default rows,
// ignores carousel rows, and removes the recognizer on disconnect.
TEST_F(OmniboxPopupViewControllerTest,
       TouchDownPrerenderEnabledAttachesRecognizerAndForwardsCallbacks) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kOmniboxPrerenderOnTouchDown);

  OmniboxPopupViewController* popup_view_controller =
      [[OmniboxPopupViewController alloc]
          initWithPresentationContext:OmniboxPresentationContext::kLocationBar];
  popup_view_controller.mutator = mutator_;
  [popup_view_controller view];

  UITableView* table_view = chrome_test_util::FindViewByClass<UITableView>(
      popup_view_controller.view);
  ASSERT_NE(table_view, nil);
  OmniboxPopupTouchDownGestureRecognizer* touch_down_recognizer = nil;
  for (UIGestureRecognizer* recognizer in table_view.gestureRecognizers) {
    touch_down_recognizer =
        base::apple::ObjCCast<OmniboxPopupTouchDownGestureRecognizer>(
            recognizer);
    if (touch_down_recognizer) {
      break;
    }
  }
  ASSERT_NE(touch_down_recognizer, nil);
  ASSERT_EQ(static_cast<id>(touch_down_recognizer.prerenderDelegate),
            static_cast<id>(popup_view_controller));

  id<AutocompleteSuggestionGroup> carousel_group =
      [AutocompleteSuggestionGroupImpl
          groupWithTitle:@""
             suggestions:GenerateMockSuggestions(2u)
            displayStyle:SuggestionGroupDisplayStyleCarousel
                    type:SuggestionGroupType::kUnspecifiedSuggestionGroup];
  NSArray<id<AutocompleteSuggestionGroup>>* groups =
      @[ carousel_group, first_suggestion_group_ ];

  ExpectPreviewSuggestion(carousel_group.suggestions[0], YES);
  [popup_view_controller updateMatches:groups preselectedMatchGroupIndex:0];
  [mutator_ verify];

  // Carousel section rows should not trigger prerendering (`mutator_` is a
  // strict mock and would fail on an unexpected call).
  [touch_down_recognizer.prerenderDelegate
               touchDownGestureRecognizer:touch_down_recognizer
      detectedPrerenderGestureAtIndexPath:[NSIndexPath indexPathForRow:0
                                                             inSection:0]];

  // Default section row forwards suggestion and absolute row (1 carousel row
  // above + row 2 = absolute row 3).
  [[mutator_ expect] prerenderSuggestion:first_suggestion_group_.suggestions[2]
                                   inRow:3];
  [touch_down_recognizer.prerenderDelegate
               touchDownGestureRecognizer:touch_down_recognizer
      detectedPrerenderGestureAtIndexPath:[NSIndexPath indexPathForRow:2
                                                             inSection:1]];
  [mutator_ verify];

  // Disconnect detaches the recognizer.
  [popup_view_controller disconnect];
  EXPECT_FALSE(
      [table_view.gestureRecognizers containsObject:touch_down_recognizer]);
}

}  // namespace
