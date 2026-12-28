// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/assistant/ui/assistant_container_view_controller.h"

#import "base/test/ios/wait_util.h"
#import "base/test/scoped_feature_list.h"
#import "base/time/time.h"
#import "ios/chrome/browser/assistant/ui/assistant_container_delegate.h"
#import "ios/chrome/browser/assistant/ui/assistant_container_detent.h"
#import "ios/chrome/browser/assistant/ui/assistant_container_layout_utils.h"
#import "ios/chrome/browser/keyboard/ui_bundled/UIKeyCommand+Chrome.h"
#import "ios/chrome/browser/keyboard/ui_bundled/key_command_actions.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/browser_layout_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/layout_state_test_passkey_factory.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/scene_layout_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/tab_grid_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/test/fake_scene_state.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/util/util_swift.h"
#import "ios/chrome/common/ui/util/constraints_ui_util.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/app/uikit_test_util.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/l10n/l10n_util.h"

// Expose private methods needed for testing.
@interface AssistantContainerViewController (ExposedMethods)
- (void)updateHeightConstraint;
- (NSInteger)absoluteMaxHeight;
- (void)handlePanGesture:(UIPanGestureRecognizer*)gesture;
- (void)handleDimmingViewTap:(UITapGestureRecognizer*)gesture;
- (void)handleGrabberButtonTapped:(UIButton*)sender;
- (BOOL)isGrabberHidden;
@end

// Expose accessors for private properties.
@interface AssistantContainerViewController (TestingHelpers)
@property(nonatomic, readonly) NSLayoutConstraint* heightConstraint;
@property(nonatomic, readonly) UIPanGestureRecognizer* headerPanGesture;
@property(nonatomic, readonly) NSLayoutConstraint* outerBottomConstraint;
@property(nonatomic, readonly) UIButton* grabberButton;
@property(nonatomic, assign) BOOL isAnimating;
@end

// Implementation of property testing helpers using KVC.
@implementation AssistantContainerViewController (TestingHelpers)
- (NSLayoutConstraint*)heightConstraint {
  return [self valueForKey:@"_heightConstraint"];
}
- (UIPanGestureRecognizer*)headerPanGesture {
  return [self valueForKey:@"_headerPanGesture"];
}
- (NSLayoutConstraint*)outerBottomConstraint {
  return [self valueForKey:@"_outerBottomConstraint"];
}
- (UIButton*)grabberButton {
  return [[self valueForKey:@"_assistantContainerView"]
      valueForKey:@"_grabberButton"];
}
@end

namespace {

using layout_state::LayoutStateTestPassKeyFactory;

class AssistantContainerViewControllerTest : public PlatformTest {
 protected:
  AssistantContainerViewControllerTest() {
    UIViewController* child = [[UIViewController alloc] init];
    view_controller_ =
        [[AssistantContainerViewController alloc] initWithViewController:child];
    view_controller_.minimizedDetentHeight =
        kAssistantContainerMinimizedDetentHeight;

    // Setup view hierarchy with fixed bounds.
    window_ = [[UIWindow alloc]
        initWithWindowScene:chrome_test_util::GetAnyWindowScene()];
    window_.frame = CGRectMake(0, 0, 320, 580);
    window_.backgroundColor = [UIColor whiteColor];

    UIViewController* rootVC = [[UIViewController alloc] init];
    rootVC.view.frame = window_.bounds;

    [rootVC addChildViewController:view_controller_];
    [rootVC.view addSubview:view_controller_.view];
    [view_controller_ didMoveToParentViewController:rootVC];

    view_controller_.view.translatesAutoresizingMaskIntoConstraints = NO;
    AddSameConstraints(view_controller_.view, rootVC.view);

    window_.rootViewController = rootVC;
    [window_ makeKeyAndVisible];

    // Trigger loadView and viewDidLoad.
    [window_ layoutIfNeeded];
  }

  void TearDown() override {
    view_controller_.accessibilityNotificationPoster = nil;
    PlatformTest::TearDown();
  }

  // Installs a recorder block on `view_controller_` to capture posted
  // accessibility notifications.
  void InstallAccessibilityNotificationRecorder() {
    ResetAccessibilityNotifications();
    view_controller_.accessibilityNotificationPoster =
        ^(UIAccessibilityNotifications notification, id argument) {
          accessibility_notification_count_++;
          last_accessibility_notification_ = notification;
          last_accessibility_argument_ = argument;
        };
  }

  // Resets the recorded accessibility notification state.
  void ResetAccessibilityNotifications() {
    accessibility_notification_count_ = 0;
    last_accessibility_notification_ = 0;
    last_accessibility_argument_ = nil;
  }

  AssistantContainerViewController* view_controller_;
  UIWindow* window_;
  NSUInteger accessibility_notification_count_ = 0;
  UIAccessibilityNotifications last_accessibility_notification_ = 0;
  id last_accessibility_argument_ = nil;
};

// Tests that the container snaps to the nearest detent.
TEST_F(AssistantContainerViewControllerTest, SnapsToNearestDetent) {
  [view_controller_ setDetents:{AssistantContainerDetent::kMinimized,
                                AssistantContainerDetent::kLarge}];

  // Simulate current height closer to small detent.
  view_controller_.heightConstraint.constant =
      kAssistantContainerMinimizedDetentHeight + 10.0;
  [view_controller_ updateHeightConstraint];
  EXPECT_EQ(view_controller_.heightConstraint.constant,
            static_cast<CGFloat>(kAssistantContainerMinimizedDetentHeight));

  // Simulate current height closer to large detent.
  view_controller_.heightConstraint.constant =
      [view_controller_ absoluteMaxHeight] - 10.0;
  [view_controller_ updateHeightConstraint];
  EXPECT_EQ(view_controller_.heightConstraint.constant,
            [view_controller_ absoluteMaxHeight]);
}

// Tests that the container snaps back to the only detent.
TEST_F(AssistantContainerViewControllerTest, SnapsToSingleDetent) {
  [view_controller_ setDetents:{AssistantContainerDetent::kMinimized}];

  // Simulate current height being off target.
  view_controller_.heightConstraint.constant =
      [view_controller_ absoluteMaxHeight] / 2.0;
  [view_controller_ updateHeightConstraint];
  EXPECT_EQ(view_controller_.heightConstraint.constant,
            static_cast<CGFloat>(kAssistantContainerMinimizedDetentHeight));
}

// Tests that updating the minimizedDetentHeight property dynamically updates
// the active constraints and heights.
TEST_F(AssistantContainerViewControllerTest, UpdatesMinimizedDetentHeight) {
  [view_controller_ setDetents:{AssistantContainerDetent::kMinimized}];

  // Verify the default minimal height remains valid.
  view_controller_.heightConstraint.constant =
      kAssistantContainerMinimizedDetentHeight - 10.0;
  [view_controller_ updateHeightConstraint];
  EXPECT_EQ(view_controller_.heightConstraint.constant,
            static_cast<CGFloat>(kAssistantContainerMinimizedDetentHeight));

  // Update the minimal height assignment.
  CGFloat new_min_height = kAssistantContainerMinimizedDetentHeight + 50.0;
  view_controller_.minimizedDetentHeight = new_min_height;

  // The active constraint must now correctly lock to the new min height.
  view_controller_.heightConstraint.constant = new_min_height - 10.0;
  [view_controller_ updateHeightConstraint];
  EXPECT_EQ(view_controller_.heightConstraint.constant, new_min_height);
}

// Tests that updating the `mediumDetentHeight` property in points dynamically
// updates the medium detent height, clamps values strictly between
// `minimizedDetentHeight` and `absoluteMaxHeight`, and resets to default when
// `std::nullopt`.
TEST_F(AssistantContainerViewControllerTest, UpdatesMediumDetentHeight) {
  [view_controller_ setDetents:{AssistantContainerDetent::kMedium}];

  NSInteger max_height = [view_controller_ absoluteMaxHeight];
  constexpr CGFloat kDefaultMediumRatio = 0.5;
  NSInteger default_medium_height = max_height * kDefaultMediumRatio;
  EXPECT_EQ(
      [view_controller_ heightForDetent:AssistantContainerDetent::kMedium],
      default_medium_height);

  constexpr NSInteger kCustomMediumHeight = 350;
  view_controller_.mediumDetentHeight = kCustomMediumHeight;
  EXPECT_EQ(
      [view_controller_ heightForDetent:AssistantContainerDetent::kMedium],
      kCustomMediumHeight);

  // Heights at or below `minimizedDetentHeight` clamp to
  // `minimizedDetentHeight + 1` so `kMedium` remains strictly above
  // `kMinimized`.
  view_controller_.mediumDetentHeight = view_controller_.minimizedDetentHeight;
  EXPECT_EQ(
      [view_controller_ heightForDetent:AssistantContainerDetent::kMedium],
      view_controller_.minimizedDetentHeight + 1);

  // Heights at or above `max_height` clamp to `max_height - 1` so `kMedium`
  // remains strictly below `kLarge`.
  view_controller_.mediumDetentHeight = max_height;
  EXPECT_EQ(
      [view_controller_ heightForDetent:AssistantContainerDetent::kMedium],
      max_height - 1);

  view_controller_.mediumDetentHeight = std::nullopt;
  EXPECT_EQ(
      [view_controller_ heightForDetent:AssistantContainerDetent::kMedium],
      default_medium_height);
}

// Tests that updating the `mediumDetentPercentage` property dynamically updates
// the medium detent height, clamps the computed height strictly between
// `minimizedDetentHeight` and `absoluteMaxHeight`, is overridden when
// `mediumDetentHeight` (in points) is set, and resets to the default 50% ratio
// when `std::nullopt`.
TEST_F(AssistantContainerViewControllerTest, UpdatesMediumDetentPercentage) {
  [view_controller_ setDetents:{AssistantContainerDetent::kMedium}];

  CGFloat max_height = [view_controller_ absoluteMaxHeight];
  NSInteger default_medium_height = max_height * 0.5;
  EXPECT_EQ(
      [view_controller_ heightForDetent:AssistantContainerDetent::kMedium],
      default_medium_height);

  // Setting 60% updates the medium detent height to 60% of `max_height`.
  view_controller_.mediumDetentPercentage = 60;
  EXPECT_EQ(
      [view_controller_ heightForDetent:AssistantContainerDetent::kMedium],
      static_cast<NSInteger>(max_height * 0.6));

  // Setting 80% updates the medium detent height to 80% of `max_height`.
  view_controller_.mediumDetentPercentage = 80;
  EXPECT_EQ(
      [view_controller_ heightForDetent:AssistantContainerDetent::kMedium],
      static_cast<NSInteger>(max_height * 0.8));

  // Percentages that produce a height at or below `minimizedDetentHeight` clamp
  // the height to `minimizedDetentHeight + 1`, and percentages at or above 100%
  // clamp the height to `max_height - 1`.
  view_controller_.mediumDetentPercentage = 5;
  EXPECT_EQ(5, view_controller_.mediumDetentPercentage);
  EXPECT_EQ(
      [view_controller_ heightForDetent:AssistantContainerDetent::kMedium],
      view_controller_.minimizedDetentHeight + 1);

  view_controller_.mediumDetentPercentage = 100;
  EXPECT_EQ(100, view_controller_.mediumDetentPercentage);
  EXPECT_EQ(
      [view_controller_ heightForDetent:AssistantContainerDetent::kMedium],
      static_cast<NSInteger>(max_height) - 1);

  // Explicit `mediumDetentHeight` in points takes precedence over percentage.
  view_controller_.mediumDetentPercentage = 60;
  view_controller_.mediumDetentHeight = 350;
  EXPECT_EQ(
      [view_controller_ heightForDetent:AssistantContainerDetent::kMedium],
      350);

  // Clearing both restores the default 50% ratio.
  view_controller_.mediumDetentHeight = std::nullopt;
  view_controller_.mediumDetentPercentage = std::nullopt;
  EXPECT_EQ(
      [view_controller_ heightForDetent:AssistantContainerDetent::kMedium],
      default_medium_height);

  // The `kAssistantContainer` feature parameter overrides
  // `mediumDetentPercentage`.
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kAssistantContainer,
      {{kAssistantContainerMediumDetentPercentParam, "80"}});
  view_controller_.mediumDetentPercentage = 60;
  EXPECT_EQ(
      [view_controller_ heightForDetent:AssistantContainerDetent::kMedium],
      static_cast<NSInteger>(max_height * 0.8));
}

// Tests that specific limits are respected.
TEST_F(AssistantContainerViewControllerTest, RespectsLimits) {
  [view_controller_ setDetents:{AssistantContainerDetent::kLarge}];
  [view_controller_ updateHeightConstraint];

  // Should clamp to max height.
  EXPECT_NEAR(view_controller_.heightConstraint.constant,
              [view_controller_ absoluteMaxHeight], 0.1);
}

// Tests that setting detents in an unsorted order properly sorts them,
// ensuring limits successfully clamp back to valid boundaries.
TEST_F(AssistantContainerViewControllerTest, SortsDetentsCorrectly) {
  // Pass them in shuffled order: large, small, medium.
  [view_controller_ setDetents:{AssistantContainerDetent::kLarge,
                                AssistantContainerDetent::kMinimized,
                                AssistantContainerDetent::kMedium}];

  // Implicitly verify sorting structure by clamping to extremes and seeing if
  // it correctly attaches to valid boundaries, avoiding out-of-order crashes.
  view_controller_.heightConstraint.constant =
      kAssistantContainerMinimizedDetentHeight - 10.0;
  [view_controller_ updateHeightConstraint];
  EXPECT_EQ(view_controller_.heightConstraint.constant,
            static_cast<CGFloat>(kAssistantContainerMinimizedDetentHeight));

  view_controller_.heightConstraint.constant =
      [view_controller_ absoluteMaxHeight] + 10.0;
  [view_controller_ updateHeightConstraint];
  EXPECT_EQ(view_controller_.heightConstraint.constant,
            [view_controller_ absoluteMaxHeight]);
}

// Tests that the container cannot be effectively resized if only one detent is
// provided. When the drag is released, the container should snap back to
// the single detent.
TEST_F(AssistantContainerViewControllerTest, OneDetentPreventsResizing) {
  // Set 1 detent.
  [view_controller_ setDetents:{AssistantContainerDetent::kMinimized}];

  // Simulate a drag extending the height.
  view_controller_.heightConstraint.constant =
      [view_controller_ absoluteMaxHeight] / 2.0;

  // Update constraints (simulating gesture end).
  [view_controller_ updateHeightConstraint];

  // Verify it snaps back to the single detent size.
  EXPECT_EQ(view_controller_.heightConstraint.constant,
            static_cast<CGFloat>(kAssistantContainerMinimizedDetentHeight));
}

// Tests that the delegate can intercept the pan gesture.
TEST_F(AssistantContainerViewControllerTest, DelegateInterceptsPanGesture) {
  id delegate_mock = OCMProtocolMock(@protocol(AssistantContainerDelegate));
  view_controller_.delegate = delegate_mock;

  OCMExpect([delegate_mock
                       assistantContainer:view_controller_
                shouldInterceptPanGesture:view_controller_.headerPanGesture])
      .andReturn(YES);

  [view_controller_ handlePanGesture:view_controller_.headerPanGesture];

  EXPECT_OCMOCK_VERIFY(delegate_mock);
}

// Tests that the container processes the pan gesture when the delegate allows
// it.
TEST_F(AssistantContainerViewControllerTest, DelegateAllowsPanGesture) {
  id delegate_mock = OCMProtocolMock(@protocol(AssistantContainerDelegate));
  view_controller_.delegate = delegate_mock;

  OCMExpect([delegate_mock
                       assistantContainer:view_controller_
                shouldInterceptPanGesture:view_controller_.headerPanGesture])
      .andReturn(NO);

  [view_controller_ handlePanGesture:view_controller_.headerPanGesture];

  EXPECT_OCMOCK_VERIFY(delegate_mock);
}

// Tests that passing an invalid detent to animateToDetent is safely ignored.
TEST_F(AssistantContainerViewControllerTest, AnimateToDetentInvalidIdentifier) {
  [view_controller_ setDetents:{AssistantContainerDetent::kMinimized,
                                AssistantContainerDetent::kMedium}];

  CGFloat initial_height = view_controller_.heightConstraint.constant;

  // Attempt to animate to a non-existent detent.
  [view_controller_ animateToDetent:AssistantContainerDetent::kLarge
                           duration:0.0
                              curve:UIViewAnimationCurveEaseInOut];

  // The height should remain unchanged.
  EXPECT_EQ(initial_height, view_controller_.heightConstraint.constant);
}

// Tests that passing a valid identifier updates the height constraint.
TEST_F(AssistantContainerViewControllerTest, AnimateToDetentValid) {
  [view_controller_ setDetents:{AssistantContainerDetent::kMinimized,
                                AssistantContainerDetent::kLarge}];

  id delegate_mock = OCMProtocolMock(@protocol(AssistantContainerDelegate));
  view_controller_.delegate = delegate_mock;

  OCMExpect([delegate_mock assistantContainer:view_controller_
       animateAlongsideTransitionToPercentage:1.0]);

  // Expect the delegate to be notified of the detent change.
  OCMExpect([delegate_mock
      assistantContainer:view_controller_
         didChangeDetent:AssistantContainerDetent::kLarge]);

  [view_controller_ animateToDetent:AssistantContainerDetent::kLarge
                           duration:0.0
                              curve:UIViewAnimationCurveEaseInOut];

  // Height constraint should now be exactly the large detent value.
  EXPECT_EQ([view_controller_ absoluteMaxHeight],
            view_controller_.heightConstraint.constant);

  EXPECT_OCMOCK_VERIFY(delegate_mock);
}

// Tests that animateToDetent without parameters uses default duration and
// curve.
TEST_F(AssistantContainerViewControllerTest, AnimateToDetentDefault) {
  [view_controller_ setDetents:{AssistantContainerDetent::kMinimized,
                                AssistantContainerDetent::kLarge}];

  id delegate_mock = OCMProtocolMock(@protocol(AssistantContainerDelegate));
  view_controller_.delegate = delegate_mock;

  OCMExpect([delegate_mock assistantContainer:view_controller_
       animateAlongsideTransitionToPercentage:1.0]);

  OCMExpect([delegate_mock
      assistantContainer:view_controller_
         didChangeDetent:AssistantContainerDetent::kLarge]);

  [view_controller_ animateToDetent:AssistantContainerDetent::kLarge];

  EXPECT_EQ([view_controller_ absoluteMaxHeight],
            view_controller_.heightConstraint.constant);

  EXPECT_OCMOCK_VERIFY(delegate_mock);
}

// Tests that the delegate is notified of detent height updates on layout and
// orientation changes.
TEST_F(AssistantContainerViewControllerTest,
       NotifiesDelegateOnDetentHeightUpdates) {
  id delegate_mock = OCMProtocolMock(@protocol(AssistantContainerDelegate));
  view_controller_.delegate = delegate_mock;

  // Initial layout should notify the delegate.
  OCMExpect([delegate_mock
      assistantContainerDidUpdateDetentHeights:view_controller_]);
  [view_controller_.view setNeedsLayout];
  [view_controller_.view layoutIfNeeded];
  EXPECT_OCMOCK_VERIFY(delegate_mock);

  // Orientation / size transition should notify the delegate again.
  id<UIViewControllerTransitionCoordinator> mock_coordinator =
      OCMProtocolMock(@protocol(UIViewControllerTransitionCoordinator));
  OCMStub([mock_coordinator animateAlongsideTransition:[OCMArg any]
                                            completion:[OCMArg any]])
      .andDo(^(NSInvocation* invocation) {
        void* raw_completion = nullptr;
        [invocation getArgument:&raw_completion atIndex:3];
        void (^completion)(id<UIViewControllerTransitionCoordinatorContext>) =
            (__bridge void (^)(
                id<UIViewControllerTransitionCoordinatorContext>))
                raw_completion;
        if (completion) {
          completion(nil);
        }
      });

  OCMExpect([delegate_mock
      assistantContainerDidUpdateDetentHeights:view_controller_]);
  [view_controller_ viewWillTransitionToSize:CGSizeMake(580, 320)
                   withTransitionCoordinator:mock_coordinator];
  [view_controller_.view setNeedsLayout];
  [view_controller_.view layoutIfNeeded];

  EXPECT_OCMOCK_VERIFY(delegate_mock);
}

// Tests that tapping the dimming view when in the large detent dismisses the
// container back to the minimized detent.
TEST_F(AssistantContainerViewControllerTest, HandleDimmingViewTap) {
  [view_controller_ setDetents:{AssistantContainerDetent::kMinimized,
                                AssistantContainerDetent::kLarge}];

  // Force the container to the large detent to simulate an expanded state.
  [view_controller_ animateToDetent:AssistantContainerDetent::kLarge
                           duration:0.0
                              curve:UIViewAnimationCurveEaseInOut];

  // Verify it is at the large detent.
  EXPECT_EQ([view_controller_ absoluteMaxHeight],
            view_controller_.heightConstraint.constant);

  // Simulate a tap on the dimming view.
  UITapGestureRecognizer* dummy_gesture = [[UITapGestureRecognizer alloc] init];
  [view_controller_ performSelector:@selector(handleDimmingViewTap:)
                         withObject:dummy_gesture];

  // After the tap, it should have triggered a transition to minimized.
  [view_controller_.view layoutIfNeeded];
  EXPECT_EQ(view_controller_.heightConstraint.constant,
            static_cast<CGFloat>(kAssistantContainerMinimizedDetentHeight));
}

// Tests that tapping the grabber button cycles through detents.
TEST_F(AssistantContainerViewControllerTest, CyclesThroughDetentsOnTap) {
  [view_controller_ setDetents:{AssistantContainerDetent::kMinimized,
                                AssistantContainerDetent::kMedium,
                                AssistantContainerDetent::kLarge}];

  id delegate_mock = OCMProtocolMock(@protocol(AssistantContainerDelegate));
  view_controller_.delegate = delegate_mock;

  // Force the container to the minimized detent to start.
  [view_controller_ animateToDetent:AssistantContainerDetent::kMinimized
                           duration:0.0
                              curve:UIViewAnimationCurveEaseInOut];

  // Tap 1: Minimized -> Medium.
  OCMExpect([delegate_mock
      assistantContainer:view_controller_
         didChangeDetent:AssistantContainerDetent::kMedium]);
  [view_controller_ handleGrabberButtonTapped:nil];
  EXPECT_OCMOCK_VERIFY(delegate_mock);
  view_controller_.isAnimating = NO;
  // Tap 2: Medium -> Large.
  OCMExpect([delegate_mock
      assistantContainer:view_controller_
         didChangeDetent:AssistantContainerDetent::kLarge]);
  [view_controller_ handleGrabberButtonTapped:nil];
  EXPECT_OCMOCK_VERIFY(delegate_mock);
  view_controller_.isAnimating = NO;

  // Tap 3: Large -> Minimized.
  OCMExpect([delegate_mock
      assistantContainer:view_controller_
         didChangeDetent:AssistantContainerDetent::kMinimized]);
  [view_controller_ handleGrabberButtonTapped:nil];
  EXPECT_OCMOCK_VERIFY(delegate_mock);
  view_controller_.isAnimating = NO;
}

// Tests that SceneLayoutState updates trigger layout updates.
TEST_F(AssistantContainerViewControllerTest, UpdatesLayoutOnLayoutStateChange) {
  web::WebTaskEnvironment task_environment;
  std::unique_ptr<TestProfileIOS> profile = TestProfileIOS::Builder().Build();
  FakeSceneState* scene_state =
      [[FakeSceneState alloc] initWithProfile:profile.get()];
  std::unique_ptr<TestBrowser> browser =
      std::make_unique<TestBrowser>(profile.get(), scene_state);
  BrowserLayoutState* layout_state = browser->GetBrowserLayoutState();

  view_controller_.browserLayoutState = layout_state;
  view_controller_.sceneLayoutState = scene_state.layoutState;

  // Initially unsupported, should be in sheet mode.
  EXPECT_EQ(view_controller_.presentationContext,
            AssistantPresentationContext::kSheet);

  // Update state to supported.
  [scene_state.layoutState
      setContainedLayoutSupported:YES
                          passKey:LayoutStateTestPassKeyFactory::
                                      CreateSceneKey()];

  // Should switch to panel mode.
  EXPECT_EQ(view_controller_.presentationContext,
            AssistantPresentationContext::kPanel);
  view_controller_.browserLayoutState = nil;
  [scene_state shutdown];
}

// Tests that performing accessibility escape when in the large detent moves
// the container to the minimized detent.
TEST_F(AssistantContainerViewControllerTest,
       AccessibilityPerformEscapeToMinimized) {
  [view_controller_ setDetents:{AssistantContainerDetent::kMinimized,
                                AssistantContainerDetent::kLarge}];

  [view_controller_ animateToDetent:AssistantContainerDetent::kLarge
                           duration:0.0
                              curve:UIViewAnimationCurveEaseInOut];

  BOOL handled = [view_controller_ accessibilityPerformEscape];
  EXPECT_TRUE(handled);
  [window_ layoutIfNeeded];

  EXPECT_EQ(view_controller_.heightConstraint.constant,
            static_cast<CGFloat>(kAssistantContainerMinimizedDetentHeight));
}

// Tests that performing accessibility escape when in the minimized detent
// requests dismissal from the delegate.
TEST_F(AssistantContainerViewControllerTest,
       AccessibilityPerformEscapeRequestsDismissal) {
  [view_controller_ setDetents:{AssistantContainerDetent::kMinimized,
                                AssistantContainerDetent::kLarge}];

  [view_controller_ animateToDetent:AssistantContainerDetent::kMinimized
                           duration:0.0
                              curve:UIViewAnimationCurveEaseInOut];

  id delegate_mock = OCMProtocolMock(@protocol(AssistantContainerDelegate));
  view_controller_.delegate = delegate_mock;

  OCMExpect(
      [delegate_mock assistantContainerDidRequestDismissal:view_controller_]);

  BOOL handled = [view_controller_ accessibilityPerformEscape];
  EXPECT_TRUE(handled);

  EXPECT_OCMOCK_VERIFY(delegate_mock);
}

// Tests that keyCommands contains the escape key command and
// canBecomeFirstResponder is YES.
TEST_F(AssistantContainerViewControllerTest, KeyCommandsAndFirstResponder) {
  EXPECT_TRUE(view_controller_.canBecomeFirstResponder);

  NSArray<UIKeyCommand*>* commands = view_controller_.keyCommands;
  ASSERT_EQ(1u, commands.count);
  UIKeyCommand* escapeCommand = commands.firstObject;
  EXPECT_TRUE(
      [escapeCommand.input isEqualToString:UIKeyCommand.cr_close.input]);
  EXPECT_EQ(escapeCommand.modifierFlags, UIKeyCommand.cr_close.modifierFlags);
  EXPECT_EQ(escapeCommand.action, @selector(keyCommand_close));
}

// Tests that performing accessibility escape when kMinimized is already active
// and no delegate is set returns NO.
TEST_F(AssistantContainerViewControllerTest,
       AccessibilityPerformEscapeNotHandledWithoutDelegate) {
  [view_controller_ setDetents:{AssistantContainerDetent::kMinimized,
                                AssistantContainerDetent::kLarge}];

  [view_controller_ animateToDetent:AssistantContainerDetent::kMinimized
                           duration:0.0
                              curve:UIViewAnimationCurveEaseInOut];

  view_controller_.delegate = nil;

  BOOL handled = [view_controller_ accessibilityPerformEscape];
  EXPECT_FALSE(handled);
}

// Tests that setting guideName and layoutGuideCenter dynamically updates
// the container's bottom constraint to anchor to the resolved guide.
TEST_F(AssistantContainerViewControllerTest, AnchorsToLayoutGuide) {
  // Create a mock LayoutGuideCenter.
  NSString* const kMockGuideName = @"MockGuide";
  id layout_guide_center_mock = OCMClassMock([LayoutGuideCenter class]);

  // Create an anchor view and add it to the same view hierarchy.
  UIView* anchor_view = [[UIView alloc] init];
  anchor_view.translatesAutoresizingMaskIntoConstraints = NO;
  [window_.rootViewController.view addSubview:anchor_view];

  // Stub referencedViewUnderName: to return our anchor view.
  OCMStub([layout_guide_center_mock referencedViewUnderName:kMockGuideName])
      .andReturn(anchor_view);

  // Assign guideName and layoutGuideCenter.
  view_controller_.layoutGuideCenter = layout_guide_center_mock;
  view_controller_.guideName = kMockGuideName;

  // Trigger layout pass.
  [window_ layoutIfNeeded];

  // Retrieve the private outerBottomConstraint using the type-safe accessor.
  NSLayoutConstraint* outer_bottom_constraint =
      view_controller_.outerBottomConstraint;

  // Verify that the constraint is active and resolved against the anchor
  // view's top anchor.
  ASSERT_NE(nil, outer_bottom_constraint);
  EXPECT_TRUE(outer_bottom_constraint.active);
  EXPECT_EQ(outer_bottom_constraint.secondAnchor, anchor_view.topAnchor);
}

// Tests that setting grabberHidden dynamically hides the grabber button and
// disables header pan resizing.
TEST_F(AssistantContainerViewControllerTest,
       GrabberHiddenDisablesInteractions) {
  EXPECT_FALSE([view_controller_ isGrabberHidden]);
  EXPECT_TRUE(view_controller_.headerPanGesture.enabled);
  EXPECT_FALSE(view_controller_.grabberButton.hidden);

  [view_controller_ setGrabberHidden:YES animated:NO];
  EXPECT_TRUE([view_controller_ isGrabberHidden]);
  EXPECT_TRUE(view_controller_.headerPanGesture.enabled);
  EXPECT_TRUE(view_controller_.grabberButton.hidden);

  [view_controller_ setGrabberHidden:NO animated:NO];
  EXPECT_FALSE([view_controller_ isGrabberHidden]);
  EXPECT_TRUE(view_controller_.headerPanGesture.enabled);
  EXPECT_FALSE(view_controller_.grabberButton.hidden);
}

// Tests that setting grabberHidden dynamically with animation hides the grabber
// button and disables header pan resizing after the animation completes.
TEST_F(AssistantContainerViewControllerTest,
       GrabberHiddenDisablesInteractionsAnimated) {
  EXPECT_FALSE([view_controller_ isGrabberHidden]);
  EXPECT_TRUE(view_controller_.headerPanGesture.enabled);
  EXPECT_FALSE(view_controller_.grabberButton.hidden);

  [view_controller_ setGrabberHidden:YES animated:YES];
  EXPECT_TRUE([view_controller_ isGrabberHidden]);
  // During animation, interactions are disabled immediately.
  EXPECT_FALSE(view_controller_.headerPanGesture.enabled);
  EXPECT_FALSE(view_controller_.grabberButton.enabled);

  // Wait for the animation to complete.
  constexpr double kAnimationDelayDelta = 0.1;
  const base::TimeDelta delay = base::Seconds(
      kAssistantGrabberVisibilityAnimationDuration + kAnimationDelayDelta);
  base::test::ios::SpinRunLoopWithMinDelay(delay);

  EXPECT_TRUE(view_controller_.headerPanGesture.enabled);
  EXPECT_TRUE(view_controller_.grabberButton.hidden);

  [view_controller_ setGrabberHidden:NO animated:YES];
  EXPECT_FALSE([view_controller_ isGrabberHidden]);
  // During animation, interactions are disabled immediately.
  EXPECT_FALSE(view_controller_.headerPanGesture.enabled);
  EXPECT_FALSE(view_controller_.grabberButton.enabled);

  // Wait for the animation to complete.
  base::test::ios::SpinRunLoopWithMinDelay(delay);

  EXPECT_TRUE(view_controller_.headerPanGesture.enabled);
  EXPECT_FALSE(view_controller_.grabberButton.hidden);
}

// Tests that largestUndimmedDetent defaults to kMedium and controls background
// dimming and dimming view tap handling.
TEST_F(AssistantContainerViewControllerTest,
       LargestUndimmedDetentControlsDimmingAndTap) {
  EXPECT_EQ(view_controller_.largestUndimmedDetent,
            kDefaultLargestUndimmedDetent);

  [view_controller_ setDetents:{AssistantContainerDetent::kMinimized,
                                AssistantContainerDetent::kMedium,
                                AssistantContainerDetent::kLarge}];

  // At kMedium (the default largestUndimmedDetent), the dimming view should not
  // be dimmed and tapping it should not collapse the container.
  [view_controller_ animateToDetent:AssistantContainerDetent::kMedium
                           duration:0.0
                              curve:UIViewAnimationCurveEaseInOut];
  CGFloat medium_height = view_controller_.heightConstraint.constant;
  EXPECT_EQ(0.0, view_controller_.dimmingView.alpha);

  UITapGestureRecognizer* dummy_gesture = [[UITapGestureRecognizer alloc] init];
  [view_controller_ handleDimmingViewTap:dummy_gesture];
  EXPECT_EQ(medium_height, view_controller_.heightConstraint.constant);

  // Setting largestUndimmedDetent to kMinimized should dim kMedium and allow
  // tapping the dimming view to collapse to kMinimized.
  view_controller_.largestUndimmedDetent = AssistantContainerDetent::kMinimized;
  EXPECT_NEAR(kMaxBackgroundDimmingAlpha, view_controller_.dimmingView.alpha,
              0.001);

  [view_controller_ handleDimmingViewTap:dummy_gesture];
  [view_controller_.view layoutIfNeeded];
  EXPECT_EQ(view_controller_.heightConstraint.constant,
            static_cast<CGFloat>(kAssistantContainerMinimizedDetentHeight));
  view_controller_.isAnimating = NO;
}

// Tests that `assistantContainerView.accessibilityViewIsModal` remains YES
// across undimmed and dimmed sheet detents and in panel mode when presented
// over browser content.
TEST_F(AssistantContainerViewControllerTest,
       AccessibilityViewIsModalAcrossSheetDetentsAndPanel) {
  [view_controller_ setDetents:{AssistantContainerDetent::kMinimized,
                                AssistantContainerDetent::kMedium,
                                AssistantContainerDetent::kLarge}];
  view_controller_.largestUndimmedDetent = AssistantContainerDetent::kMedium;

  // By default (`tabGridState` nil), `kMinimized`, `kMedium`, and `kLarge` are
  // all modal.
  EXPECT_EQ(nil, view_controller_.tabGridState);
  [view_controller_ animateToDetent:AssistantContainerDetent::kMinimized
                           duration:0.0
                              curve:UIViewAnimationCurveEaseInOut];
  EXPECT_EQ(0.0, view_controller_.dimmingView.alpha);
  EXPECT_TRUE(view_controller_.assistantContainerView.accessibilityViewIsModal);

  [view_controller_ animateToDetent:AssistantContainerDetent::kMedium
                           duration:0.0
                              curve:UIViewAnimationCurveEaseInOut];
  EXPECT_EQ(0.0, view_controller_.dimmingView.alpha);
  EXPECT_TRUE(view_controller_.assistantContainerView.accessibilityViewIsModal);

  [view_controller_ animateToDetent:AssistantContainerDetent::kLarge
                           duration:0.0
                              curve:UIViewAnimationCurveEaseInOut];
  EXPECT_GT(view_controller_.dimmingView.alpha, 0.0);
  EXPECT_TRUE(view_controller_.assistantContainerView.accessibilityViewIsModal);

  // Switching to panel presentation keeps `accessibilityViewIsModal` YES.
  view_controller_.presentationContext = AssistantPresentationContext::kPanel;
  [window_ layoutIfNeeded];
  EXPECT_TRUE(view_controller_.assistantContainerView.accessibilityViewIsModal);
}

// Tests that `assistantContainerView.accessibilityViewIsModal` is NO when
// undimmed over the Tab Grid (`tabGridState.tabGridVisible == YES`), YES when
// dimmed at `kLarge`, and YES again when exiting the Tab Grid or clearing
// `tabGridState` at an undimmed detent.
TEST_F(AssistantContainerViewControllerTest,
       AccessibilityViewIsNotModalWhenUndimmedOverTabGrid) {
  TabGridState* tab_grid_state = [[TabGridState alloc] init];
  view_controller_.tabGridState = tab_grid_state;
  [view_controller_ setDetents:{AssistantContainerDetent::kMinimized,
                                AssistantContainerDetent::kMedium,
                                AssistantContainerDetent::kLarge}];
  view_controller_.largestUndimmedDetent = AssistantContainerDetent::kMedium;
  [view_controller_ animateToDetent:AssistantContainerDetent::kMinimized
                           duration:0.0
                              curve:UIViewAnimationCurveEaseInOut];
  EXPECT_TRUE(view_controller_.assistantContainerView.accessibilityViewIsModal);

  // Entering the Tab Grid while undimmed at `kMinimized` immediately clears
  // modal state so the Tab Grid remains accessible to VoiceOver.
  tab_grid_state.tabGridVisible = YES;
  EXPECT_EQ(0.0, view_controller_.dimmingView.alpha);
  EXPECT_FALSE(
      view_controller_.assistantContainerView.accessibilityViewIsModal);

  [view_controller_ animateToDetent:AssistantContainerDetent::kMedium
                           duration:0.0
                              curve:UIViewAnimationCurveEaseInOut];
  EXPECT_EQ(0.0, view_controller_.dimmingView.alpha);
  EXPECT_FALSE(
      view_controller_.assistantContainerView.accessibilityViewIsModal);

  // Dimmed at `kLarge` over the Tab Grid: modal.
  [view_controller_ animateToDetent:AssistantContainerDetent::kLarge
                           duration:0.0
                              curve:UIViewAnimationCurveEaseInOut];
  EXPECT_GT(view_controller_.dimmingView.alpha, 0.0);
  EXPECT_TRUE(view_controller_.assistantContainerView.accessibilityViewIsModal);

  // Returning to undimmed `kMedium` over the Tab Grid restores non-modal state,
  // and exiting the Tab Grid immediately restores modal state without a detent
  // change.
  [view_controller_ animateToDetent:AssistantContainerDetent::kMedium
                           duration:0.0
                              curve:UIViewAnimationCurveEaseInOut];
  EXPECT_EQ(0.0, view_controller_.dimmingView.alpha);
  EXPECT_FALSE(
      view_controller_.assistantContainerView.accessibilityViewIsModal);

  tab_grid_state.tabGridVisible = NO;
  EXPECT_EQ(0.0, view_controller_.dimmingView.alpha);
  EXPECT_TRUE(view_controller_.assistantContainerView.accessibilityViewIsModal);

  // Assigning an already-visible `TabGridState` immediately clears modal state
  // at an undimmed detent, and clearing `tabGridState` detaches observation and
  // restores modal state.
  TabGridState* visible_tab_grid_state = [[TabGridState alloc] init];
  visible_tab_grid_state.tabGridVisible = YES;
  view_controller_.tabGridState = visible_tab_grid_state;
  EXPECT_FALSE(
      view_controller_.assistantContainerView.accessibilityViewIsModal);

  view_controller_.tabGridState = nil;
  EXPECT_TRUE(view_controller_.assistantContainerView.accessibilityViewIsModal);
  visible_tab_grid_state.tabGridVisible = NO;
  visible_tab_grid_state.tabGridVisible = YES;
  EXPECT_TRUE(view_controller_.assistantContainerView.accessibilityViewIsModal);
}

// Tests that adding the container view to a parent view with different size
// class traits before `didMoveToParentViewController:` does not crash when
// trait changes fire before parent-relative bottom constraints are created.
TEST_F(AssistantContainerViewControllerTest,
       TraitChangeBeforeDidMoveToParentViewController) {
  UIViewController* child = [[UIViewController alloc] init];
  AssistantContainerViewController* container_vc =
      [[AssistantContainerViewController alloc] initWithViewController:child];
  container_vc.minimizedDetentHeight = kAssistantContainerMinimizedDetentHeight;

  // Load the view before moving to the parent view controller so trait change
  // registration in `viewDidLoad` is active.
  UIView* container_view = container_vc.view;
  ASSERT_TRUE(container_view);

  UIViewController* parent_vc = [[UIViewController alloc] init];
  parent_vc.view.frame = window_.bounds;
  // Force a trait difference relative to the unparented container view.
  UIUserInterfaceSizeClass initial_size_class =
      container_vc.traitCollection.horizontalSizeClass;
  parent_vc.traitOverrides.horizontalSizeClass =
      initial_size_class == UIUserInterfaceSizeClassRegular
          ? UIUserInterfaceSizeClassCompact
          : UIUserInterfaceSizeClassRegular;
  [window_.rootViewController.view addSubview:parent_vc.view];
  [window_ layoutIfNeeded];

  [parent_vc addChildViewController:container_vc];
  [parent_vc.view addSubview:container_view];
  [parent_vc.view layoutIfNeeded];
  [container_vc didMoveToParentViewController:parent_vc];
  [parent_vc.view layoutIfNeeded];

  EXPECT_NE(nil, container_vc.outerBottomConstraint);
  [parent_vc.view removeFromSuperview];
}

// Tests that `viewDidAppear:` does not post an accessibility notification,
// `completePresentationAnimation` posts
// `UIAccessibilityScreenChangedNotification` targeting the grabber button, and
// resetting `accessibilityNotificationPoster` to nil restores a non-nil
// default poster.
TEST_F(AssistantContainerViewControllerTest,
       PostsScreenChangedNotificationOnPresentationCompletion) {
  EXPECT_NE(nil, view_controller_.accessibilityNotificationPoster);
  InstallAccessibilityNotificationRecorder();

  [view_controller_ viewDidAppear:YES];
  EXPECT_EQ(0u, accessibility_notification_count_);

  [view_controller_ completePresentationAnimation];
  EXPECT_EQ(1u, accessibility_notification_count_);
  EXPECT_EQ(UIAccessibilityScreenChangedNotification,
            last_accessibility_notification_);
  EXPECT_NSEQ(view_controller_.grabberButton, last_accessibility_argument_);

  view_controller_.accessibilityNotificationPoster = nil;
  EXPECT_NE(nil, view_controller_.accessibilityNotificationPoster);
}

// Tests that `completePresentationAnimation` posts
// `UIAccessibilityAnnouncementNotification` instead of
// `UIAccessibilityScreenChangedNotification` when `announceArrivalOnly` is YES.
TEST_F(
    AssistantContainerViewControllerTest,
    PostsArrivalAnnouncementOnPresentationCompletionWhenAnnounceArrivalOnly) {
  view_controller_.announceArrivalOnly = YES;
  InstallAccessibilityNotificationRecorder();

  [view_controller_ completePresentationAnimation];
  EXPECT_EQ(1u, accessibility_notification_count_);
  EXPECT_EQ(UIAccessibilityAnnouncementNotification,
            last_accessibility_notification_);
  EXPECT_NSEQ(l10n_util::GetNSString(
                  IDS_IOS_ASSISTANT_SHEET_GRABBER_ACCESSIBILITY_LABEL),
              last_accessibility_argument_);
}

// Tests that detent changes do not post
// `UIAccessibilityAnnouncementNotification` before
// `completePresentationAnimation`, and post
// `UIAccessibilityAnnouncementNotification` with the grabber's accessibility
// value once presentation completes.
TEST_F(AssistantContainerViewControllerTest,
       SuppressesDetentAnnouncementBeforePresentationCompletes) {
  InstallAccessibilityNotificationRecorder();

  [view_controller_ viewDidAppear:YES];
  [view_controller_ animateToDetent:AssistantContainerDetent::kMedium
                           duration:0.0
                              curve:UIViewAnimationCurveEaseInOut];
  EXPECT_EQ(0u, accessibility_notification_count_);

  [view_controller_ completePresentationAnimation];
  EXPECT_EQ(1u, accessibility_notification_count_);
  EXPECT_EQ(UIAccessibilityScreenChangedNotification,
            last_accessibility_notification_);

  ResetAccessibilityNotifications();

  [view_controller_ animateToDetent:AssistantContainerDetent::kLarge
                           duration:0.0
                              curve:UIViewAnimationCurveEaseInOut];
  EXPECT_EQ(1u, accessibility_notification_count_);
  EXPECT_EQ(UIAccessibilityAnnouncementNotification,
            last_accessibility_notification_);
  ASSERT_NE(nil, view_controller_.grabberButton.accessibilityValue);
  EXPECT_NSEQ(l10n_util::GetNSString(IDS_IOS_ASSISTANT_GRABBER_VALUE_LARGE),
              view_controller_.grabberButton.accessibilityValue);
  EXPECT_NSEQ(view_controller_.grabberButton.accessibilityValue,
              last_accessibility_argument_);
}

// Tests that the container accessibility identifier updates synchronously for
// non-animated transitions, is cleared while an animation is in flight, and
// updates once the animation completes.
TEST_F(AssistantContainerViewControllerTest,
       DefersDetentAccessibilityIdentifierUntilAnimationCompletes) {
  [view_controller_ setDetents:{AssistantContainerDetent::kMinimized,
                                AssistantContainerDetent::kMedium,
                                AssistantContainerDetent::kLarge}];

  [view_controller_ animateToDetent:AssistantContainerDetent::kMinimized
                           duration:0.0
                              curve:UIViewAnimationCurveEaseInOut];
  EXPECT_NSEQ(kAssistantContainerDetentMinimizedIdentifier,
              view_controller_.assistantContainerView.accessibilityIdentifier);

  [view_controller_ animateToDetent:AssistantContainerDetent::kLarge
                           duration:0.3
                              curve:UIViewAnimationCurveEaseInOut];
  EXPECT_TRUE(view_controller_.isAnimating);
  EXPECT_EQ(nil,
            view_controller_.assistantContainerView.accessibilityIdentifier);

  view_controller_.isAnimating = NO;
  EXPECT_NSEQ(kAssistantContainerDetentLargeIdentifier,
              view_controller_.assistantContainerView.accessibilityIdentifier);

  // A zero-duration detent update during an in-flight animation (e.g., initial
  // presentation) keeps the identifier deferred until the animation completes.
  view_controller_.isAnimating = YES;
  [view_controller_ animateToDetent:AssistantContainerDetent::kMedium
                           duration:0.0
                              curve:UIViewAnimationCurveEaseInOut];
  EXPECT_TRUE(view_controller_.isAnimating);
  EXPECT_EQ(nil,
            view_controller_.assistantContainerView.accessibilityIdentifier);

  view_controller_.isAnimating = NO;
  EXPECT_NSEQ(kAssistantContainerDetentMediumIdentifier,
              view_controller_.assistantContainerView.accessibilityIdentifier);
}

}  // namespace
