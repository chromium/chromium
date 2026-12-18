// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/bwg/ui/gemini_container_view_controller.h"

#import "ios/chrome/browser/assistant/ui/assistant_container_detent.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_intervention_view_controller.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_constants.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_view_controller.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_view_data.h"
#import "ios/chrome/browser/intelligence/bwg/ui/gemini_container_mutator.h"
#import "ios/chrome/browser/intelligence/bwg/ui/gemini_header_configurations.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_constants.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/intelligence/ui/intelligence_header_configuration.h"
#import "ios/chrome/browser/intelligence/ui/intelligence_header_item.h"
#import "ios/chrome/browser/intelligence/ui/intelligence_header_view.h"
#import "ios/chrome/test/app/uikit_test_util.h"
#import "ios/chrome/test/scoped_key_window.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"

@interface FakeGeminiContainerMutator : NSObject <GeminiContainerMutator>
@property(nonatomic, assign) BOOL keyboardDidShowCalled;
@property(nonatomic, assign) CGFloat actuationHeight;
@property(nonatomic, assign) BOOL keyboardDidHideCalled;
@property(nonatomic, assign) BOOL actuationInterventionRequested;
@property(nonatomic, copy) NSString* lastTriggeredHeaderItemIdentifier;
@end

@implementation FakeGeminiContainerMutator
- (void)containerKeyboardDidShowWithDuration:(NSTimeInterval)duration
                                       curve:(UIViewAnimationCurve)curve {
  self.keyboardDidShowCalled = YES;
}

- (void)keyboardDidHide {
  self.keyboardDidHideCalled = YES;
}

- (void)containerDidChangeActuationHeight:(CGFloat)height {
  self.actuationHeight = height;
}

- (void)containerDidRequestActuationIntervention {
  self.actuationInterventionRequested = YES;
}

- (void)containerDidTriggerHeaderItemWithIdentifier:(NSString*)identifier {
  self.lastTriggeredHeaderItemIdentifier = identifier;
}
@end

namespace {

// Fitting heights of `FakeWrappingInterventionViewController`, which wraps
// below `kInterventionWrappingWidth`.
constexpr CGFloat kInterventionWrappingWidth = 250.0;
constexpr CGFloat kWideInterventionHeight = 60.0;
constexpr CGFloat kNarrowInterventionHeight = 120.0;

}  // namespace

// Intervention whose fitting height depends on its width, like a wrapping card,
// without depending on font metrics.
@interface FakeWrappingInterventionViewController
    : ActuationInterventionViewController
// Width of the last measurement.
@property(nonatomic, readonly) CGFloat lastMeasuredWidth;
// Number of measurements.
@property(nonatomic, readonly) NSUInteger measurementCount;
@end

@implementation FakeWrappingInterventionViewController
- (CGFloat)fittingHeightForWidth:(CGFloat)width {
  _lastMeasuredWidth = width;
  _measurementCount++;
  return width < kInterventionWrappingWidth ? kNarrowInterventionHeight
                                            : kWideInterventionHeight;
}
@end

namespace {

// Returns whether `view` or one of its ancestors is hidden.
bool IsHiddenInHierarchy(UIView* view) {
  for (UIView* ancestor = view; ancestor; ancestor = ancestor.superview) {
    if (ancestor.hidden) {
      return true;
    }
  }
  return false;
}

// Titles used in `CreateHeaderConfigurations` and test assertions.
NSString* const kMinimizedHeaderTitle = @"Minimized Title";
NSString* const kMinimizedHeaderSubtitle = @"Minimized Subtitle";
NSString* const kMediumHeaderTitle = @"Medium Title";
NSString* const kLargeHeaderTitle = @"Large Title";

// Builds a `GeminiHeaderConfigurations` bundle with distinct titles per detent
// and condensed density at minimized vs. regular at medium and large.
GeminiHeaderConfigurations* CreateHeaderConfigurations(
    NSArray<IntelligenceHeaderItem*>* minimized_secondary_items) {
  IntelligenceHeaderConfiguration* minimized =
      [[IntelligenceHeaderConfiguration alloc]
          initWithLeadingIcon:nil
                        title:kMinimizedHeaderTitle
                     subtitle:kMinimizedHeaderSubtitle
                     activity:IntelligenceHeaderActivity::kActive
                      density:IntelligenceHeaderDensity::kCondensed
                  primaryItem:nil
               secondaryItems:minimized_secondary_items];
  IntelligenceHeaderConfiguration* medium =
      [[IntelligenceHeaderConfiguration alloc]
          initWithLeadingIcon:nil
                        title:kMediumHeaderTitle
                     subtitle:nil
                     activity:IntelligenceHeaderActivity::kActive
                      density:IntelligenceHeaderDensity::kRegular
                  primaryItem:nil
               secondaryItems:nil];
  IntelligenceHeaderConfiguration* large =
      [[IntelligenceHeaderConfiguration alloc]
          initWithLeadingIcon:nil
                        title:kLargeHeaderTitle
                     subtitle:nil
                     activity:IntelligenceHeaderActivity::kActive
                      density:IntelligenceHeaderDensity::kRegular
                  primaryItem:nil
               secondaryItems:nil];
  return [[GeminiHeaderConfigurations alloc]
      initWithMinimizedConfiguration:minimized
                 mediumConfiguration:medium
                  largeConfiguration:large];
}

// Returns the persistent container header view inside `root`.
IntelligenceHeaderView* FindHeaderView(UIView* root) {
  return chrome_test_util::FindViewById<IntelligenceHeaderView>(
      root, kGeminiContainerHeaderAccessibilityIdentifier);
}

}  // namespace

class GeminiContainerViewControllerTest : public PlatformTest {
 protected:
  GeminiContainerViewControllerTest() {
    child_view_controller_ = [[UIViewController alloc] init];
    internal_text_field_ =
        [[UITextField alloc] initWithFrame:CGRectMake(0, 0, 100, 30)];
    [child_view_controller_.view addSubview:internal_text_field_];

    container_view_controller_ = [[GeminiContainerViewController alloc]
        initWithWorklogViewController:nil
           interventionViewController:nil];
    [container_view_controller_ setGeminiViewController:child_view_controller_];
    mutator_ = [[FakeGeminiContainerMutator alloc] init];
    container_view_controller_.mutator = mutator_;

    [scoped_key_window_.Get() addSubview:container_view_controller_.view];

    external_text_field_ =
        [[UITextField alloc] initWithFrame:CGRectMake(0, 100, 100, 30)];
    [scoped_key_window_.Get() addSubview:external_text_field_];
  }

  ~GeminiContainerViewControllerTest() override {
    [internal_text_field_ resignFirstResponder];
    [external_text_field_ resignFirstResponder];
  }

  void PostKeyboardWillShowNotification() {
    NSDictionary* user_info = @{
      UIKeyboardAnimationDurationUserInfoKey : @(0),
      UIKeyboardAnimationCurveUserInfoKey : @(UIViewAnimationCurveLinear),
    };
    [[NSNotificationCenter defaultCenter]
        postNotificationName:UIKeyboardWillShowNotification
                      object:nil
                    userInfo:user_info];
  }

  ScopedKeyWindow scoped_key_window_;
  UIViewController* child_view_controller_;
  UITextField* internal_text_field_;
  UITextField* external_text_field_;
  GeminiContainerViewController* container_view_controller_;
  FakeGeminiContainerMutator* mutator_;
};

// Fixture for the actuation layout, which only runs where the actor is
// supported.
class GeminiContainerViewControllerActuationTest
    : public GeminiContainerViewControllerTest {
 protected:
  void SetUp() override {
    GeminiContainerViewControllerTest::SetUp();
    if (!IsGeminiActorFormFactorSupported()) {
      GTEST_SKIP() << "The actor is unsupported on this form factor.";
    }
  }
};

// Tests that when an external view is first responder, keyboard notifications
// are ignored by the GeminiContainerViewController.
TEST_F(GeminiContainerViewControllerTest,
       IgnoreKeyboardWhenExternalViewIsFirstResponder) {
  [external_text_field_ becomeFirstResponder];
  EXPECT_TRUE([external_text_field_ isFirstResponder]);

  PostKeyboardWillShowNotification();

  EXPECT_FALSE(mutator_.keyboardDidShowCalled);
}

// Tests that when a view inside GeminiContainerViewController is first
// responder, keyboard notifications are forwarded to the delegate.
TEST_F(GeminiContainerViewControllerTest,
       HandleKeyboardWhenInternalViewIsFirstResponder) {
  [internal_text_field_ becomeFirstResponder];
  EXPECT_TRUE([internal_text_field_ isFirstResponder]);

  PostKeyboardWillShowNotification();

  EXPECT_TRUE(mutator_.keyboardDidShowCalled);
}

// Tests that `UIKeyboardDidHideNotification` is forwarded to the mutator.
TEST_F(GeminiContainerViewControllerTest, HandleKeyboardDidHide) {
  [[NSNotificationCenter defaultCenter]
      postNotificationName:UIKeyboardDidHideNotification
                    object:nil];

  EXPECT_TRUE(mutator_.keyboardDidHideCalled);
}

// Tests that updateZeroStateVisibility updates
// zeroStateViewController view hidden state and contentHeight reflects the
// visible content.
TEST_F(GeminiContainerViewControllerTest, TestUpdateZeroStateVisibility) {
  UIViewController* zero_state_view_controller =
      [[UIViewController alloc] init];
  [zero_state_view_controller.view.heightAnchor constraintEqualToConstant:280.0]
      .active = YES;
  [child_view_controller_.view.heightAnchor constraintEqualToConstant:80.0]
      .active = YES;

  GeminiContainerViewController* container =
      [[GeminiContainerViewController alloc] initWithWorklogViewController:nil
                                                interventionViewController:nil];
  container.zeroStateViewController = zero_state_view_controller;
  [scoped_key_window_.Get() addSubview:container.view];
  [container loadViewIfNeeded];
  [container setGeminiViewController:child_view_controller_];

  [container updateZeroStateVisibility:YES];
  EXPECT_FALSE(zero_state_view_controller.view.hidden);
  EXPECT_EQ([container contentHeight], 388.0);

  [container updateZeroStateVisibility:NO];
  EXPECT_TRUE(zero_state_view_controller.view.hidden);
  EXPECT_EQ([container contentHeight], 108.0);

  [container setHasPadding:NO];
  EXPECT_EQ([container contentHeight], 80.0);

  [container updateZeroStateVisibility:YES];
  EXPECT_EQ([container contentHeight], 360.0);

  [container.view removeFromSuperview];
}

// Tests that inside content has padding on all 4 sides and does not touch the
// container edges when not minimized, and has 0 padding when minimized.
TEST_F(GeminiContainerViewControllerTest, TestContentPadding) {
  constexpr CGFloat kContainerPadding = 14.0;
  GeminiContainerViewController* container =
      [[GeminiContainerViewController alloc] initWithWorklogViewController:nil
                                                interventionViewController:nil];
  [scoped_key_window_.Get() addSubview:container.view];
  container.view.frame = CGRectMake(0, 0, 300, 400);
  [container.view setNeedsLayout];
  [container.view layoutIfNeeded];

  // The first subview added to `container.view` is the content view wrapper.
  UIView* content_view = container.view.subviews.firstObject;
  ASSERT_TRUE(content_view != nil);

  EXPECT_EQ(content_view.frame.origin.x, kContainerPadding);
  EXPECT_EQ(content_view.frame.origin.y, kContainerPadding);
  EXPECT_EQ(content_view.frame.size.width,
            container.view.bounds.size.width - 2 * kContainerPadding);
  EXPECT_EQ(content_view.frame.size.height,
            container.view.bounds.size.height - 2 * kContainerPadding);

  // When minimized, padding should be 0.
  [container setHasPadding:NO];
  [container.view setNeedsLayout];
  [container.view layoutIfNeeded];

  EXPECT_EQ(content_view.frame.origin.x, 0.0);
  EXPECT_EQ(content_view.frame.origin.y, 0.0);
  EXPECT_EQ(content_view.frame.size.width, container.view.bounds.size.width);
  EXPECT_EQ(content_view.frame.size.height, container.view.bounds.size.height);

  // When expanded again, padding is restored.
  [container setHasPadding:YES];
  [container.view setNeedsLayout];
  [container.view layoutIfNeeded];

  EXPECT_EQ(content_view.frame.origin.x, kContainerPadding);
  EXPECT_EQ(content_view.frame.origin.y, kContainerPadding);
  EXPECT_EQ(content_view.frame.size.width,
            container.view.bounds.size.width - 2 * kContainerPadding);
  EXPECT_EQ(content_view.frame.size.height,
            container.view.bounds.size.height - 2 * kContainerPadding);

  [container.view removeFromSuperview];
}

// Tests that during actuation, the worklog replaces the Gemini content, except
// at the expanded mode where the Gemini content is shown between the worklog
// header and the intervention. The intervention is hidden while minimized.
TEST_F(GeminiContainerViewControllerActuationTest,
       TestActuationContentVisibility) {
  ActuationWorklogViewController* worklog_view_controller =
      [[ActuationWorklogViewController alloc] init];
  ActuationInterventionViewController* intervention_view_controller =
      [[ActuationInterventionViewController alloc] init];
  GeminiContainerViewController* container =
      [[GeminiContainerViewController alloc]
          initWithWorklogViewController:worklog_view_controller
             interventionViewController:intervention_view_controller];
  [scoped_key_window_.Get() addSubview:container.view];
  [container loadViewIfNeeded];
  [container setGeminiViewController:child_view_controller_];
  UIView* gemini_view = child_view_controller_.view;
  UIView* worklog_view = worklog_view_controller.view;
  UIView* intervention_view = intervention_view_controller.view;

  [container setWorklogDisplayMode:ActuationWorklogDisplayModeExpanded];
  [container setActuationActive:YES];
  [worklog_view_controller setActuationActive:YES];
  EXPECT_FALSE(IsHiddenInHierarchy(gemini_view));
  EXPECT_FALSE(IsHiddenInHierarchy(worklog_view));
  EXPECT_FALSE(IsHiddenInHierarchy(intervention_view));

  [container setWorklogDisplayMode:ActuationWorklogDisplayModeCompact];
  EXPECT_TRUE(IsHiddenInHierarchy(gemini_view));
  EXPECT_FALSE(IsHiddenInHierarchy(worklog_view));
  EXPECT_FALSE(IsHiddenInHierarchy(intervention_view));

  [container setWorklogDisplayMode:ActuationWorklogDisplayModeMinimized];
  EXPECT_TRUE(IsHiddenInHierarchy(gemini_view));
  EXPECT_FALSE(IsHiddenInHierarchy(worklog_view));
  EXPECT_TRUE(IsHiddenInHierarchy(intervention_view));

  [container setActuationActive:NO];
  EXPECT_FALSE(IsHiddenInHierarchy(gemini_view));
  EXPECT_TRUE(IsHiddenInHierarchy(worklog_view));
  EXPECT_TRUE(IsHiddenInHierarchy(intervention_view));

  [container.view removeFromSuperview];
}

// Tests that the actuation state set before the view loads is applied once it
// loads.
TEST_F(GeminiContainerViewControllerActuationTest,
       TestActuationStateBeforeViewLoad) {
  ActuationWorklogViewController* worklog_view_controller =
      [[ActuationWorklogViewController alloc] init];
  ActuationInterventionViewController* intervention_view_controller =
      [[ActuationInterventionViewController alloc] init];
  GeminiContainerViewController* container =
      [[GeminiContainerViewController alloc]
          initWithWorklogViewController:worklog_view_controller
             interventionViewController:intervention_view_controller];
  [container setWorklogDisplayMode:ActuationWorklogDisplayModeCompact];
  [container setActuationActive:YES];

  [container loadViewIfNeeded];
  [worklog_view_controller setActuationActive:YES];
  EXPECT_FALSE(IsHiddenInHierarchy(worklog_view_controller.view));
  EXPECT_FALSE(IsHiddenInHierarchy(intervention_view_controller.view));
}

// Tests that the reported actuation height fits the compact worklog and the
// intervention below it, and that it is reported again when the intervention
// changes or actuation starts.
TEST_F(GeminiContainerViewControllerActuationTest, TestActuationHeight) {
  ActuationWorklogViewController* worklog_view_controller =
      [[ActuationWorklogViewController alloc] init];
  ActuationInterventionViewController* intervention_view_controller =
      [[ActuationInterventionViewController alloc] init];
  GeminiContainerViewController* container =
      [[GeminiContainerViewController alloc]
          initWithWorklogViewController:worklog_view_controller
             interventionViewController:intervention_view_controller];
  container.mutator = mutator_;
  [scoped_key_window_.Get() addSubview:container.view];
  container.view.frame = CGRectMake(0, 0, 300, 600);
  [container setWorklogDisplayMode:ActuationWorklogDisplayModeCompact];
  // Laid out first so that the children are measured at the container width.
  [container.view layoutIfNeeded];
  [container setActuationActive:YES];
  CGFloat worklog_height = [worklog_view_controller
      heightForDisplayMode:ActuationWorklogDisplayModeCompact];
  CGFloat insets_height = 2 * intelligence::actor::kSpacingLarge;
  EXPECT_DOUBLE_EQ(mutator_.actuationHeight, worklog_height + insets_height);

  ActuationInterventionAction* action = [[ActuationInterventionAction alloc]
      initWithIdentifier:InterventionActionIdentifier::kContinue
                   title:@"Continue"];
  [intervention_view_controller
      setIntervention:[ActuationInterventionData
                          rowItemWithActions:@[ action ]]];
  CGFloat intervention_height = [intervention_view_controller fittingHeight];
  EXPECT_GT(intervention_height, 0.0);
  CGFloat expected_height =
      worklog_height + intervention_height + insets_height;
  EXPECT_DOUBLE_EQ(mutator_.actuationHeight, expected_height);

  // In a container of the reported height, the intervention starts right below
  // the worklog's compact content. Frames are rounded to pixels.
  container.view.frame = CGRectMake(0, 0, 300, mutator_.actuationHeight);
  [container.view layoutIfNeeded];
  EXPECT_NEAR(
      CGRectGetMinY(worklog_view_controller.view.frame) + worklog_height,
      CGRectGetMinY(intervention_view_controller.view.frame), 1.0);

  mutator_.actuationHeight = 0;
  [container setActuationActive:NO];
  [container setActuationActive:YES];
  EXPECT_DOUBLE_EQ(mutator_.actuationHeight, expected_height);

  [intervention_view_controller setIntervention:nil];
  EXPECT_DOUBLE_EQ(mutator_.actuationHeight, worklog_height + insets_height);

  [container.view removeFromSuperview];
}

// Tests that at the expanded mode, the worklog and the intervention keep their
// measured heights, even when the Gemini content prefers another height, and
// that the Gemini content fills the space between them.
TEST_F(GeminiContainerViewControllerActuationTest,
       TestExpandedActuationLayout) {
  ActuationWorklogViewController* worklog_view_controller =
      [[ActuationWorklogViewController alloc] init];
  ActuationInterventionViewController* intervention_view_controller =
      [[ActuationInterventionViewController alloc] init];
  GeminiContainerViewController* container =
      [[GeminiContainerViewController alloc]
          initWithWorklogViewController:worklog_view_controller
             interventionViewController:intervention_view_controller];
  [scoped_key_window_.Get() addSubview:container.view];
  container.view.frame = CGRectMake(0, 0, 300, 600);
  [container setGeminiViewController:child_view_controller_];
  UIView* gemini_view = child_view_controller_.view;
  // Simulates the Gemini SDK view preferring a height of its own.
  NSLayoutConstraint* preferred_height_constraint =
      [gemini_view.heightAnchor constraintEqualToConstant:100];
  preferred_height_constraint.priority = UILayoutPriorityDefaultHigh;
  preferred_height_constraint.active = YES;
  ActuationInterventionAction* action = [[ActuationInterventionAction alloc]
      initWithIdentifier:InterventionActionIdentifier::kContinue
                   title:@"Continue"];
  [intervention_view_controller
      setIntervention:[ActuationInterventionData
                          rowItemWithActions:@[ action ]]];

  [container setActuationActive:YES];
  [container setWorklogDisplayMode:ActuationWorklogDisplayModeExpanded];
  [container.view layoutIfNeeded];

  CGRect worklog_frame = worklog_view_controller.view.frame;
  CGRect intervention_frame = intervention_view_controller.view.frame;
  CGRect gemini_frame = [gemini_view convertRect:gemini_view.bounds
                                          toView:container.view];
  EXPECT_NEAR(CGRectGetHeight(worklog_frame),
              [worklog_view_controller
                  heightForDisplayMode:ActuationWorklogDisplayModeExpanded],
              1.0);
  EXPECT_NEAR(CGRectGetHeight(intervention_frame),
              [intervention_view_controller fittingHeight], 1.0);
  EXPECT_NEAR(CGRectGetMaxY(intervention_frame),
              600 - intelligence::actor::kSpacingLarge, 1.0);
  EXPECT_NEAR(CGRectGetMinY(gemini_frame), CGRectGetMaxY(worklog_frame), 1.0);
  EXPECT_NEAR(CGRectGetMaxY(gemini_frame), CGRectGetMinY(intervention_frame),
              1.0);

  [container.view removeFromSuperview];
}

// Tests that in a container shorter than the worklog and the intervention, the
// intervention keeps its height right below the worklog, to be clipped rather
// than squeezed.
TEST_F(GeminiContainerViewControllerActuationTest,
       TestShortContainerClipsIntervention) {
  ActuationWorklogViewController* worklog_view_controller =
      [[ActuationWorklogViewController alloc] init];
  ActuationInterventionViewController* intervention_view_controller =
      [[ActuationInterventionViewController alloc] init];
  GeminiContainerViewController* container =
      [[GeminiContainerViewController alloc]
          initWithWorklogViewController:worklog_view_controller
             interventionViewController:intervention_view_controller];
  [scoped_key_window_.Get() addSubview:container.view];
  container.view.frame = CGRectMake(0, 0, 300, 600);
  ActuationInterventionAction* action = [[ActuationInterventionAction alloc]
      initWithIdentifier:InterventionActionIdentifier::kContinue
                   title:@"Continue"];
  [intervention_view_controller
      setIntervention:[ActuationInterventionData
                          rowItemWithActions:@[ action ]]];
  [container setWorklogDisplayMode:ActuationWorklogDisplayModeCompact];
  [container setActuationActive:YES];
  [container.view layoutIfNeeded];
  CGFloat intervention_height = [intervention_view_controller fittingHeight];
  CGFloat fitting_container_height =
      [worklog_view_controller
          heightForDisplayMode:ActuationWorklogDisplayModeCompact] +
      intervention_height + 2 * intelligence::actor::kSpacingLarge;

  container.view.frame = CGRectMake(0, 0, 300, fitting_container_height - 20);
  [container.view layoutIfNeeded];

  CGRect intervention_frame = intervention_view_controller.view.frame;
  EXPECT_NEAR(CGRectGetHeight(intervention_frame), intervention_height, 1.0);
  EXPECT_NEAR(CGRectGetMinY(intervention_frame),
              CGRectGetMaxY(worklog_view_controller.view.frame), 1.0);

  [container.view removeFromSuperview];
}

// Tests that a width change, e.g. between detents, re-measures the intervention
// in the layout pass seeing the new width, and that a layout at an unchanged
// width doesn't measure it again.
TEST_F(GeminiContainerViewControllerActuationTest,
       TestWidthChangeRemeasuresIntervention) {
  ActuationWorklogViewController* worklog_view_controller =
      [[ActuationWorklogViewController alloc] init];
  FakeWrappingInterventionViewController* intervention_view_controller =
      [[FakeWrappingInterventionViewController alloc] init];
  GeminiContainerViewController* container =
      [[GeminiContainerViewController alloc]
          initWithWorklogViewController:worklog_view_controller
             interventionViewController:intervention_view_controller];
  [scoped_key_window_.Get() addSubview:container.view];
  container.view.frame = CGRectMake(0, 0, 300, 600);
  [container setWorklogDisplayMode:ActuationWorklogDisplayModeCompact];
  [container setActuationActive:YES];
  [container.view layoutIfNeeded];
  UIView* intervention_view = intervention_view_controller.view;
  EXPECT_EQ(intervention_view_controller.lastMeasuredWidth, 300.0);
  EXPECT_NEAR(CGRectGetHeight(intervention_view.frame), kWideInterventionHeight,
              1.0);

  container.view.frame = CGRectMake(0, 0, 200, 600);
  [container.view layoutIfNeeded];
  EXPECT_EQ(intervention_view_controller.lastMeasuredWidth, 200.0);
  EXPECT_NEAR(CGRectGetHeight(intervention_view.frame),
              kNarrowInterventionHeight, 1.0);

  const NSUInteger measurement_count =
      intervention_view_controller.measurementCount;
  [container.view setNeedsLayout];
  [container.view layoutIfNeeded];
  EXPECT_EQ(intervention_view_controller.measurementCount, measurement_count);

  [container.view removeFromSuperview];
}

// Tests that tapping the worklog header's view button asks the mutator to
// reveal the intervention.
TEST_F(GeminiContainerViewControllerActuationTest,
       TestHeaderViewButtonRequestsIntervention) {
  ActuationWorklogViewController* worklog_view_controller =
      [[ActuationWorklogViewController alloc] init];
  GeminiContainerViewController* container =
      [[GeminiContainerViewController alloc]
          initWithWorklogViewController:worklog_view_controller
             interventionViewController:[[ActuationInterventionViewController
                                            alloc] init]];
  container.mutator = mutator_;
  [scoped_key_window_.Get() addSubview:container.view];
  IntelligenceHeaderItem* view_item = [IntelligenceHeaderItem
      callToActionWithIdentifier:kActuationHeaderViewItemIdentifier
                           title:@"View"
         accessibilityIdentifier:
             kActuationHeaderViewButtonAccessibilityIdentifier];
  ActuationHeaderContent* content =
      [[ActuationHeaderContent alloc] initWithTitle:@"Task Title"
                                           subtitle:nil
                                        primaryItem:nil
                                     secondaryItems:@[ view_item ]];
  [worklog_view_controller
      setHeaderContentVariants:[[ActuationHeaderContentVariants alloc]
                                   initWithMinimizedContent:content
                                             compactContent:content
                                            expandedContent:content]];
  [container setActuationActive:YES];
  [container setWorklogDisplayMode:ActuationWorklogDisplayModeMinimized];

  UIButton* view_button = chrome_test_util::FindViewById<UIButton>(
      container.view, kActuationHeaderViewButtonAccessibilityIdentifier);
  ASSERT_NE(view_button, nil);
  [view_button
      sendActionsForControlEvents:UIControlEventPrimaryActionTriggered];
  EXPECT_TRUE(mutator_.actuationInterventionRequested);

  [container.view removeFromSuperview];
}

// Tests that the container header starts hidden, updates on detent changes,
// hides and resets on `nil` (both the whole bundle and a `nil` per-detent
// configuration), forwards item taps to the mutator, and measures the minimized
// detent height off-detent with placeholder text for missing title/subtitle.
TEST_F(GeminiContainerViewControllerTest,
       TestHeaderConfigurationsDetentSwitchResetAndTapForwarding) {
  UIView* container_view = container_view_controller_.view;
  container_view.frame = CGRectMake(0, 0, 300, 600);
  IntelligenceHeaderView* header_view = FindHeaderView(container_view);
  ASSERT_NE(header_view, nil);
  EXPECT_TRUE(header_view.hidden);

  IntelligenceHeaderItem* view_item = [IntelligenceHeaderItem
      callToActionWithIdentifier:kActuationHeaderViewItemIdentifier
                           title:@"View"
         accessibilityIdentifier:
             kActuationHeaderViewButtonAccessibilityIdentifier];
  GeminiHeaderConfigurations* configurations =
      CreateHeaderConfigurations(@[ view_item ]);
  // Sending `kMinimized` as the very first detent is not treated as a no-op,
  // displays the minimized config, and forwards button taps through `mutator`.
  [container_view_controller_
      setHeaderConfigurations:configurations
                       detent:AssistantContainerDetent::kMinimized];
  EXPECT_FALSE(header_view.hidden);
  EXPECT_NSEQ(header_view.title, kMinimizedHeaderTitle);
  EXPECT_NSEQ(header_view.subtitle, kMinimizedHeaderSubtitle);
  EXPECT_EQ(header_view.density, IntelligenceHeaderDensity::kCondensed);
  UIButton* view_button = chrome_test_util::FindViewById<UIButton>(
      container_view, kActuationHeaderViewButtonAccessibilityIdentifier);
  ASSERT_NE(view_button, nil);
  [view_button
      sendActionsForControlEvents:UIControlEventPrimaryActionTriggered];
  EXPECT_NSEQ(mutator_.lastTriggeredHeaderItemIdentifier,
              kActuationHeaderViewItemIdentifier);

  // Switching to medium displays the medium config.
  [container_view_controller_
      setHeaderConfigurations:configurations
                       detent:AssistantContainerDetent::kMedium];
  EXPECT_FALSE(header_view.hidden);
  EXPECT_NSEQ(header_view.title, kMediumHeaderTitle);
  EXPECT_EQ(header_view.subtitle, nil);
  EXPECT_EQ(header_view.density, IntelligenceHeaderDensity::kRegular);
  EXPECT_EQ(
      chrome_test_util::FindViewById<UIButton>(
          container_view, kActuationHeaderViewButtonAccessibilityIdentifier),
      nil);

  // Pre-measuring the minimized detent height while still at medium uses the
  // minimized config without mutating the visible header.
  CGFloat minimized_height =
      [container_view_controller_ actuationMinimizedDetentHeight];
  EXPECT_GT(minimized_height, 2 * intelligence::actor::kSpacingLarge);
  EXPECT_NSEQ(header_view.title, kMediumHeaderTitle);

  // Switching to large updates the visible header locally.
  [container_view_controller_
      setHeaderConfigurations:configurations
                       detent:AssistantContainerDetent::kLarge];
  EXPECT_NSEQ(header_view.title, kLargeHeaderTitle);
  EXPECT_EQ(header_view.density, IntelligenceHeaderDensity::kRegular);

  // Clearing configurations hides and resets the header.
  [container_view_controller_
      setHeaderConfigurations:nil
                       detent:AssistantContainerDetent::kLarge];
  EXPECT_TRUE(header_view.hidden);
  EXPECT_EQ(header_view.title, nil);
  EXPECT_EQ(header_view.subtitle, nil);

  // Pre-measuring minimized height with empty text reserves two-line height via
  // placeholder text.
  IntelligenceHeaderConfiguration* empty_minimized =
      [[IntelligenceHeaderConfiguration alloc]
          initWithLeadingIcon:nil
                        title:nil
                     subtitle:nil
                     activity:IntelligenceHeaderActivity::kIdle
                      density:IntelligenceHeaderDensity::kCondensed
                  primaryItem:nil
               secondaryItems:nil];
  IntelligenceHeaderConfiguration* regular =
      [[IntelligenceHeaderConfiguration alloc]
          initWithLeadingIcon:nil
                        title:kMediumHeaderTitle
                     subtitle:nil
                     activity:IntelligenceHeaderActivity::kIdle
                      density:IntelligenceHeaderDensity::kRegular
                  primaryItem:nil
               secondaryItems:nil];
  [container_view_controller_
      setHeaderConfigurations:[[GeminiHeaderConfigurations alloc]
                                  initWithMinimizedConfiguration:empty_minimized
                                             mediumConfiguration:regular
                                              largeConfiguration:regular]
                       detent:AssistantContainerDetent::kLarge];
  EXPECT_NEAR([container_view_controller_ actuationMinimizedDetentHeight],
              minimized_height, 1.0);

  // A `nil` configuration for the active detent hides and resets the header
  // while keeping other detents configured.
  GeminiHeaderConfigurations* partial_configurations =
      [[GeminiHeaderConfigurations alloc]
          initWithMinimizedConfiguration:nil
                     mediumConfiguration:regular
                      largeConfiguration:regular];
  [container_view_controller_
      setHeaderConfigurations:partial_configurations
                       detent:AssistantContainerDetent::kMedium];
  EXPECT_FALSE(header_view.hidden);
  EXPECT_NSEQ(header_view.title, kMediumHeaderTitle);

  [container_view_controller_
      setHeaderConfigurations:partial_configurations
                       detent:AssistantContainerDetent::kMinimized];
  EXPECT_TRUE(header_view.hidden);
  EXPECT_EQ(header_view.title, nil);
  EXPECT_DOUBLE_EQ([container_view_controller_ actuationMinimizedDetentHeight],
                   2 * intelligence::actor::kSpacingLarge);
}

// Tests that header configurations and a non-default detent set before the view
// loads are applied once it loads, with the header view above the worklog view
// in z-order and actuation height reported.
TEST_F(GeminiContainerViewControllerActuationTest,
       TestHeaderConfigurationsBeforeViewLoad) {
  ActuationWorklogViewController* worklog_view_controller =
      [[ActuationWorklogViewController alloc] init];
  ActuationInterventionViewController* intervention_view_controller =
      [[ActuationInterventionViewController alloc] init];
  GeminiContainerViewController* container =
      [[GeminiContainerViewController alloc]
          initWithWorklogViewController:worklog_view_controller
             interventionViewController:intervention_view_controller];
  container.mutator = mutator_;
  [container setHeaderConfigurations:CreateHeaderConfigurations(nil)
                              detent:AssistantContainerDetent::kLarge];
  [container setWorklogDisplayMode:ActuationWorklogDisplayModeCompact];
  [container setActuationActive:YES];
  EXPECT_EQ(mutator_.actuationHeight, 0.0);

  [container loadViewIfNeeded];
  UIView* container_view = container.view;
  IntelligenceHeaderView* header_view = FindHeaderView(container_view);
  ASSERT_NE(header_view, nil);
  EXPECT_FALSE(IsHiddenInHierarchy(header_view));
  EXPECT_NSEQ(header_view.title, kLargeHeaderTitle);
  NSArray<UIView*>* subviews = container_view.subviews;
  EXPECT_GT([subviews indexOfObject:header_view],
            [subviews indexOfObject:worklog_view_controller.view]);
  EXPECT_GT(mutator_.actuationHeight, 0.0);
}

// Tests actuation visibility, expanded framing, and reported actuation height
// when container header configurations are set and cleared.
TEST_F(GeminiContainerViewControllerActuationTest,
       TestActuationLayoutAndHeightWithHeaderConfigurations) {
  ActuationWorklogViewController* worklog_view_controller =
      [[ActuationWorklogViewController alloc] init];
  ActuationInterventionViewController* intervention_view_controller =
      [[ActuationInterventionViewController alloc] init];
  GeminiContainerViewController* container =
      [[GeminiContainerViewController alloc]
          initWithWorklogViewController:worklog_view_controller
             interventionViewController:intervention_view_controller];
  container.mutator = mutator_;
  [container setGeminiViewController:child_view_controller_];
  UIView* container_view = container.view;
  [scoped_key_window_.Get() addSubview:container_view];
  container_view.frame = CGRectMake(0, 0, 300, 600);
  [container_view layoutIfNeeded];

  // Setting configurations outside actuation does not report actuation height.
  GeminiHeaderConfigurations* configurations = CreateHeaderConfigurations(nil);
  [container setHeaderConfigurations:configurations
                              detent:AssistantContainerDetent::kMedium];
  EXPECT_EQ(mutator_.actuationHeight, 0.0);

  // Compact actuation pins the worklog directly below the container header and
  // adds the medium header height to the reported actuation height.
  [container setWorklogDisplayMode:ActuationWorklogDisplayModeCompact];
  [container setActuationActive:YES];
  [container_view layoutIfNeeded];
  UIView* header_view = FindHeaderView(container_view);
  ASSERT_NE(header_view, nil);
  EXPECT_FALSE(IsHiddenInHierarchy(worklog_view_controller.view));
  EXPECT_NEAR(CGRectGetMinY(worklog_view_controller.view.frame),
              CGRectGetMaxY(header_view.frame), 1.0);
  CGFloat compact_header_height = CGRectGetHeight(header_view.frame);
  CGFloat height_with_header = mutator_.actuationHeight;
  EXPECT_NEAR(height_with_header,
              compact_header_height +
                  [worklog_view_controller
                      heightForDisplayMode:ActuationWorklogDisplayModeCompact] +
                  2 * intelligence::actor::kSpacingLarge,
              1.0);

  // Expanded actuation hides the worklog and collapses its height so the Gemini
  // content fills the space between the header and the intervention without
  // stretching the header, even when the Gemini content prefers a shorter
  // height.
  NSLayoutConstraint* preferred_height_constraint =
      [child_view_controller_.view.heightAnchor constraintEqualToConstant:100];
  preferred_height_constraint.priority = UILayoutPriorityDefaultHigh;
  preferred_height_constraint.active = YES;
  [container setHeaderConfigurations:configurations
                              detent:AssistantContainerDetent::kLarge];
  [container setWorklogDisplayMode:ActuationWorklogDisplayModeExpanded];
  [container_view layoutIfNeeded];
  EXPECT_TRUE(IsHiddenInHierarchy(worklog_view_controller.view));
  EXPECT_FALSE(IsHiddenInHierarchy(child_view_controller_.view));
  EXPECT_NEAR(CGRectGetHeight(header_view.frame), compact_header_height, 1.0);
  CGRect gemini_frame = [child_view_controller_.view
      convertRect:child_view_controller_.view.bounds
           toView:container_view];
  EXPECT_NEAR(CGRectGetMinY(gemini_frame), CGRectGetMaxY(header_view.frame),
              1.0);
  EXPECT_NEAR(CGRectGetMaxY(gemini_frame),
              CGRectGetMinY(intervention_view_controller.view.frame), 1.0);

  // Minimized actuation hides worklog and intervention while keeping header.
  [container setHeaderConfigurations:configurations
                              detent:AssistantContainerDetent::kMinimized];
  [container setWorklogDisplayMode:ActuationWorklogDisplayModeMinimized];
  [container_view layoutIfNeeded];
  EXPECT_FALSE(IsHiddenInHierarchy(header_view));
  EXPECT_TRUE(IsHiddenInHierarchy(worklog_view_controller.view));
  EXPECT_TRUE(IsHiddenInHierarchy(intervention_view_controller.view));

  // Clearing configurations drops the container header height from the report
  // and pins the worklog back to the top inset.
  [container setHeaderConfigurations:nil
                              detent:AssistantContainerDetent::kMinimized];
  [container_view layoutIfNeeded];
  EXPECT_LT(mutator_.actuationHeight, height_with_header);
  EXPECT_NEAR(CGRectGetMinY(worklog_view_controller.view.frame),
              intelligence::actor::kSpacingLarge, 1.0);

  [container_view removeFromSuperview];
}
