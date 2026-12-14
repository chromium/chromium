// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/assistant/coordinator/assistant_container_coordinator.h"

#import <UIKit/UIKit.h>

#import <memory>
#import <optional>

#import "base/apple/foundation_util.h"
#import "base/memory/raw_ptr.h"
#import "base/test/scoped_feature_list.h"
#import "ios/chrome/browser/assistant/ui/assistant_container_delegate.h"
#import "ios/chrome/browser/assistant/ui/assistant_container_detent.h"
#import "ios/chrome/browser/assistant/ui/assistant_container_presenter.h"
#import "ios/chrome/browser/assistant/ui/assistant_container_view_controller.h"
#import "ios/chrome/browser/fullscreen/coordinator/fullscreen_mediator.h"
#import "ios/chrome/browser/fullscreen/model/fullscreen_browser_agent.h"
#import "ios/chrome/browser/fullscreen/model/fullscreen_browser_agent_observer.h"
#import "ios/chrome/browser/fullscreen/public/fullscreen_metrics.h"
#import "ios/chrome/browser/shared/coordinator/layout_guide/layout_guide_scene_agent.h"
#import "ios/chrome/browser/shared/coordinator/layout_guide/layout_guide_util.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/util/layout_guide_names.h"
#import "ios/chrome/browser/shared/ui/util/util_swift.h"
#import "ios/chrome/test/app/uikit_test_util.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

@interface AssistantContainerCoordinator (Testing)
- (void)didCompletePresentationAnimationForContainer:
    (AssistantContainerViewController*)containerViewController;
@end

// Fake delegate recording detent changes and appearance callbacks reported by
// the container.
@interface FakeAssistantContainerDelegate
    : NSObject <AssistantContainerDelegate>
@property(nonatomic, assign) std::optional<AssistantContainerDetent> lastDetent;
@property(nonatomic, assign) NSInteger didAppearCallCount;
@property(nonatomic, weak)
    AssistantContainerViewController* lastAppearedContainer;
@end

@implementation FakeAssistantContainerDelegate

- (void)assistantContainer:(AssistantContainerViewController*)container
           didChangeDetent:(AssistantContainerDetent)detent {
  self.lastDetent = detent;
}

- (void)assistantContainer:(AssistantContainerViewController*)container
         didAppearAnimated:(BOOL)animated {
  self.didAppearCallCount++;
  self.lastAppearedContainer = container;
}

@end

// Fake presenter conforming to `AssistantContainerPresenter` for hosting the
// assistant container in unit tests.
@interface FakeAssistantContainerPresenterViewController
    : UIViewController <AssistantContainerPresenter>
@end

@implementation FakeAssistantContainerPresenterViewController {
  AssistantContainerViewController* _assistantContainerViewController;
}

- (void)addAssistantContainerViewController:
    (AssistantContainerViewController*)assistantContainerViewController {
  _assistantContainerViewController = assistantContainerViewController;
  [self addChildViewController:assistantContainerViewController];
  UIView* containerView = assistantContainerViewController.view;
  containerView.clipsToBounds = YES;
  containerView.translatesAutoresizingMaskIntoConstraints = NO;
  [self.view addSubview:containerView];
  NSLayoutConstraint* bottomConstraint = [containerView.bottomAnchor
      constraintEqualToAnchor:self.view.bottomAnchor];
  bottomConstraint.priority = UILayoutPriorityDefaultHigh;
  [NSLayoutConstraint activateConstraints:@[
    [containerView.topAnchor constraintEqualToAnchor:self.view.topAnchor],
    [containerView.leadingAnchor
        constraintEqualToAnchor:self.view.leadingAnchor],
    [containerView.trailingAnchor
        constraintEqualToAnchor:self.view.trailingAnchor],
    bottomConstraint,
  ]];
  [assistantContainerViewController didMoveToParentViewController:self];
}

- (void)removeAssistantContainerViewController {
  if (!_assistantContainerViewController) {
    return;
  }
  [_assistantContainerViewController willMoveToParentViewController:nil];
  [_assistantContainerViewController.view removeFromSuperview];
  [_assistantContainerViewController removeFromParentViewController];
  _assistantContainerViewController = nil;
}

- (void)setAssistantContainerVisible:(BOOL)visible {
}

- (void)setAssistantPanelActive:(BOOL)active {
}

@end

namespace {

constexpr CGRect kWindowFrame = {{0.0, 0.0}, {390.0, 844.0}};
constexpr CGFloat kBottomToolbarHeight = 50.0;
constexpr CGFloat kKeyboardHeight = 300.0;

// Simulates a bottom toolbar observer that reports its obscured inset range and
// current obscured inset proportional to `bottom_progress()`.
class FakeBottomToolbarFullscreenObserver
    : public FullscreenBrowserAgentObserver {
 public:
  void WillUpdateObscuredInsetRange(FullscreenBrowserAgent* agent) override {
    agent->AddObscuredInsetRange(UIRectEdgeBottom, 0.0, kBottomToolbarHeight);
  }

  void WillUpdateState(FullscreenBrowserAgent* agent) override {
    agent->AddObscuredInset(UIRectEdgeBottom,
                            kBottomToolbarHeight * agent->bottom_progress());
  }
};

class AssistantContainerCoordinatorTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    scoped_feature_list_.InitAndEnableFeature(kFullscreenRefactoring);

    profile_ = TestProfileIOS::Builder().Build();
    scene_state_ = [[SceneState alloc] init];
    [scene_state_ addAgent:[[LayoutGuideSceneAgent alloc] init]];
    browser_ = std::make_unique<TestBrowser>(profile_.get(), scene_state_);
    FullscreenBrowserAgent::CreateForBrowser(browser_.get());
    fullscreen_agent_ = FullscreenBrowserAgent::FromBrowser(browser_.get());
    fullscreen_agent_->AddObserver(&toolbar_fullscreen_observer_);
    fullscreen_agent_->InvalidateInsetRange();
    fullscreen_mediator_ = [[FullscreenMediator alloc]
        initWithBrowserAgent:fullscreen_agent_
                webStateList:browser_->GetWebStateList()
          browserLayoutState:browser_->GetBrowserLayoutState()];

    window_ = [[UIWindow alloc]
        initWithWindowScene:chrome_test_util::GetAnyWindowScene()];
    window_.frame = kWindowFrame;
    base_view_controller_ =
        [[FakeAssistantContainerPresenterViewController alloc] init];
    base_view_controller_.view.frame = window_.bounds;
    base_view_controller_.traitOverrides.horizontalSizeClass =
        UIUserInterfaceSizeClassCompact;
    window_.rootViewController = base_view_controller_;
    [window_ makeKeyAndVisible];
    [window_ layoutIfNeeded];

    coordinator_ = [[AssistantContainerCoordinator alloc]
        initWithPresenter:base_view_controller_
                  browser:browser_.get()];
    [coordinator_ start];
    [coordinator_
        setAssistantContainerDetents:{
                                         AssistantContainerDetent::kMinimized,
                                         AssistantContainerDetent::kMedium,
                                         AssistantContainerDetent::kLarge,
                                     }];
    delegate_ = [[FakeAssistantContainerDelegate alloc] init];
  }

  void TearDown() override {
    [coordinator_ stopAnimated:NO completion:nil];
    coordinator_ = nil;
    [fullscreen_mediator_ disconnect];
    fullscreen_mediator_ = nil;
    fullscreen_agent_->RemoveObserver(&toolbar_fullscreen_observer_);
    window_.rootViewController = nil;
    window_ = nil;
    base_view_controller_ = nil;
    delegate_ = nil;
    fullscreen_agent_ = nullptr;
    browser_.reset();
    profile_.reset();
    PlatformTest::TearDown();
  }

  // Returns the presented `AssistantContainerViewController` child.
  AssistantContainerViewController* GetPresentedContainerViewController() {
    return base::apple::ObjCCastStrict<AssistantContainerViewController>(
        base_view_controller_.childViewControllers.firstObject);
  }

  web::WebTaskEnvironment task_environment_;
  base::test::ScopedFeatureList scoped_feature_list_;
  std::unique_ptr<TestProfileIOS> profile_;
  SceneState* scene_state_ = nil;
  std::unique_ptr<TestBrowser> browser_;
  raw_ptr<FullscreenBrowserAgent> fullscreen_agent_ = nullptr;
  FakeBottomToolbarFullscreenObserver toolbar_fullscreen_observer_;
  FullscreenMediator* fullscreen_mediator_ = nil;
  UIWindow* window_ = nil;
  FakeAssistantContainerPresenterViewController* base_view_controller_ = nil;
  AssistantContainerCoordinator* coordinator_ = nil;
  FakeAssistantContainerDelegate* delegate_ = nil;
};

// Tests that keyboard obscured inset updates while `bottom_progress` is 0 do
// not minimize or translate a presented container offscreen.
TEST_F(AssistantContainerCoordinatorTest,
       KeyboardInsetUpdatesKeepContainerPresentedInFullscreen) {
  [fullscreen_mediator_
      enterFullscreenWithTrigger:FullscreenModeTransitionTrigger::kForcedByCode
                        animated:NO];
  ASSERT_EQ(0.0, fullscreen_agent_->bottom_progress());

  UIViewController* content_view_controller = [[UIViewController alloc] init];
  [coordinator_ showAssistantContainerWithContent:content_view_controller
                                         delegate:delegate_];
  [coordinator_
      animateAssistantContainerToDetent:AssistantContainerDetent::kMedium
                               duration:0
                                  curve:UIViewAnimationCurveEaseInOut];

  AssistantContainerViewController* container_view_controller =
      GetPresentedContainerViewController();
  ASSERT_TRUE(container_view_controller);
  ASSERT_TRUE(delegate_.lastDetent.has_value());
  EXPECT_EQ(AssistantContainerDetent::kMedium, delegate_.lastDetent.value());
  EXPECT_TRUE(CGAffineTransformIsIdentity(
      container_view_controller.assistantContainerView.transform));

  // Simulate keyboard appearance and dismissal updating the obscured inset
  // range without changing `bottom_progress`.
  fullscreen_agent_->SetKeyboardObscuredInset(kKeyboardHeight);
  EXPECT_EQ(AssistantContainerDetent::kMedium, delegate_.lastDetent.value());
  EXPECT_TRUE(CGAffineTransformIsIdentity(
      container_view_controller.assistantContainerView.transform));

  fullscreen_agent_->SetKeyboardObscuredInset(0.0);
  EXPECT_EQ(AssistantContainerDetent::kMedium, delegate_.lastDetent.value());
  EXPECT_TRUE(CGAffineTransformIsIdentity(
      container_view_controller.assistantContainerView.transform));
}

// Tests that actual fullscreen progress changes still minimize and translate
// the container offscreen and restore it when exiting fullscreen.
TEST_F(AssistantContainerCoordinatorTest, FollowsFullscreenProgressChanges) {
  ASSERT_EQ(1.0, fullscreen_agent_->bottom_progress());

  UIViewController* content_view_controller = [[UIViewController alloc] init];
  [coordinator_ showAssistantContainerWithContent:content_view_controller
                                         delegate:delegate_];
  [coordinator_
      animateAssistantContainerToDetent:AssistantContainerDetent::kMedium
                               duration:0
                                  curve:UIViewAnimationCurveEaseInOut];

  AssistantContainerViewController* container_view_controller =
      GetPresentedContainerViewController();
  ASSERT_TRUE(container_view_controller);
  ASSERT_TRUE(delegate_.lastDetent.has_value());
  EXPECT_EQ(AssistantContainerDetent::kMedium, delegate_.lastDetent.value());
  EXPECT_TRUE(CGAffineTransformIsIdentity(
      container_view_controller.assistantContainerView.transform));

  // Entering fullscreen should minimize and translate the container offscreen.
  [fullscreen_mediator_
      enterFullscreenWithTrigger:FullscreenModeTransitionTrigger::kForcedByCode
                        animated:NO];
  EXPECT_EQ(AssistantContainerDetent::kMinimized, delegate_.lastDetent.value());
  EXPECT_GT(container_view_controller.assistantContainerView.transform.ty, 0.0);

  // Exiting fullscreen should restore the container's identity transform.
  [fullscreen_mediator_
      exitFullscreenWithTrigger:FullscreenModeTransitionTrigger::kForcedByCode
                       animated:NO];
  EXPECT_TRUE(CGAffineTransformIsIdentity(
      container_view_controller.assistantContainerView.transform));
}

// Tests that when the container is anchored above a collapsed bottom toolbar
// (e.g. bottom omnibox in fullscreen), entering fullscreen clips subviews to
// the wrapper bounds and translates the minimized container completely below
// the window.
TEST_F(AssistantContainerCoordinatorTest,
       TranslatesMinimizedContainerOffscreenAboveBottomToolbar) {
  UIView* bottom_toolbar_view = [[UIView alloc] init];
  bottom_toolbar_view.translatesAutoresizingMaskIntoConstraints = NO;
  [base_view_controller_.view addSubview:bottom_toolbar_view];
  [NSLayoutConstraint activateConstraints:@[
    [bottom_toolbar_view.leadingAnchor
        constraintEqualToAnchor:base_view_controller_.view.leadingAnchor],
    [bottom_toolbar_view.trailingAnchor
        constraintEqualToAnchor:base_view_controller_.view.trailingAnchor],
    [bottom_toolbar_view.bottomAnchor
        constraintEqualToAnchor:base_view_controller_.view.bottomAnchor],
    [bottom_toolbar_view.heightAnchor
        constraintEqualToConstant:kBottomToolbarHeight],
  ]];
  [LayoutGuideCenterForBrowser(browser_.get())
      referenceView:bottom_toolbar_view
          underName:kSecondaryToolbarGuide];
  [window_ layoutIfNeeded];

  [coordinator_ setAssistantContainerMinimizedDetentHeight:72];
  UIViewController* content_view_controller = [[UIViewController alloc] init];
  [coordinator_ showAssistantContainerWithContent:content_view_controller
                                         delegate:delegate_];
  [coordinator_
      animateAssistantContainerToDetent:AssistantContainerDetent::kMinimized
                               duration:0
                                  curve:UIViewAnimationCurveEaseInOut];
  [window_ layoutIfNeeded];

  AssistantContainerViewController* container_view_controller =
      GetPresentedContainerViewController();
  ASSERT_TRUE(container_view_controller);
  EXPECT_TRUE(container_view_controller.view.clipsToBounds);

  [fullscreen_mediator_
      enterFullscreenWithTrigger:FullscreenModeTransitionTrigger::kForcedByCode
                        animated:NO];

  CGRect container_frame_in_window =
      [container_view_controller.assistantContainerView
          convertRect:container_view_controller.assistantContainerView.bounds
               toView:nil];
  EXPECT_GE(CGRectGetMinY(container_frame_in_window),
            CGRectGetMaxY(window_.bounds));
}

// Tests that `setAssistantContainerMediumDetentPercentage:` configures the
// presented container's medium detent percentage and resets after dismissal so
// subsequent presentations use the default medium detent height.
TEST_F(AssistantContainerCoordinatorTest,
       MediumDetentPercentageAppliesAndResetsOnDismissal) {
  constexpr NSInteger kCustomPercentage = 80;
  [coordinator_ setAssistantContainerMediumDetentPercentage:kCustomPercentage];

  UIViewController* content_view_controller = [[UIViewController alloc] init];
  [coordinator_ showAssistantContainerWithContent:content_view_controller
                                         delegate:delegate_];

  AssistantContainerViewController* container_view_controller =
      GetPresentedContainerViewController();
  ASSERT_TRUE(container_view_controller);
  ASSERT_TRUE(container_view_controller.mediumDetentPercentage.has_value());
  EXPECT_EQ(kCustomPercentage,
            container_view_controller.mediumDetentPercentage.value());

  // Dismissing the container should clear `_mediumDetentPercentage`.
  [coordinator_ dismissAssistantContainerAnimated:NO completion:nil];
  EXPECT_FALSE(GetPresentedContainerViewController());

  UIViewController* next_content_view_controller =
      [[UIViewController alloc] init];
  [coordinator_ showAssistantContainerWithContent:next_content_view_controller
                                         delegate:delegate_];
  AssistantContainerViewController* next_container_view_controller =
      GetPresentedContainerViewController();
  ASSERT_TRUE(next_container_view_controller);
  EXPECT_FALSE(
      next_container_view_controller.mediumDetentPercentage.has_value());
}

// Tests that a stale presentation completion callback from a container that
// was dismissed and replaced by a new container is ignored and does not
// prematurely complete the new container's presentation.
TEST_F(AssistantContainerCoordinatorTest,
       IgnoresStalePresentationCompletionFromReplacedContainer) {
  UIViewController* first_content = [[UIViewController alloc] init];
  [coordinator_ showAssistantContainerWithContent:first_content
                                         delegate:delegate_];
  AssistantContainerViewController* first_container =
      GetPresentedContainerViewController();
  ASSERT_TRUE(first_container);

  // Immediately dismiss the first container without animation and present a
  // second container while the first container's completion is still pending.
  [coordinator_ dismissAssistantContainerAnimated:NO completion:nil];
  UIViewController* second_content = [[UIViewController alloc] init];
  [coordinator_ showAssistantContainerWithContent:second_content
                                         delegate:delegate_];
  AssistantContainerViewController* second_container =
      GetPresentedContainerViewController();
  ASSERT_TRUE(second_container);
  ASSERT_NE(first_container, second_container);

  // A stale completion for the first container must be ignored.
  [coordinator_ didCompletePresentationAnimationForContainer:first_container];
  EXPECT_EQ(0, delegate_.didAppearCallCount);
  EXPECT_EQ(nil, delegate_.lastAppearedContainer);

  // Completing the presentation for the active second container succeeds.
  [coordinator_ didCompletePresentationAnimationForContainer:second_container];
  EXPECT_EQ(1, delegate_.didAppearCallCount);
  EXPECT_EQ(second_container, delegate_.lastAppearedContainer);
}

// Tests that dismissing the container resigns a first responder inside the
// container's content view before the dismissal animation completes.
TEST_F(AssistantContainerCoordinatorTest, DismissesKeyboardOnDismissal) {
  UIViewController* content_view_controller = [[UIViewController alloc] init];
  UITextField* text_field = [[UITextField alloc] init];
  [content_view_controller.view addSubview:text_field];

  [coordinator_ showAssistantContainerWithContent:content_view_controller
                                         delegate:delegate_];
  ASSERT_TRUE(GetPresentedContainerViewController());
  ASSERT_TRUE([text_field becomeFirstResponder]);
  ASSERT_TRUE(text_field.isFirstResponder);

  [coordinator_ dismissAssistantContainerAnimated:YES completion:nil];

  // The container is still animating out, but the keyboard must already be
  // dismissed.
  EXPECT_TRUE(GetPresentedContainerViewController());
  EXPECT_FALSE(text_field.isFirstResponder);
}

// Tests that dismissing the container does not resign a first responder outside
// the container's view hierarchy.
TEST_F(AssistantContainerCoordinatorTest,
       DoesNotDismissExternalKeyboardOnDismissal) {
  UITextField* external_text_field = [[UITextField alloc] init];
  [base_view_controller_.view addSubview:external_text_field];

  UIViewController* content_view_controller = [[UIViewController alloc] init];
  [coordinator_ showAssistantContainerWithContent:content_view_controller
                                         delegate:delegate_];
  ASSERT_TRUE(GetPresentedContainerViewController());
  ASSERT_TRUE([external_text_field becomeFirstResponder]);
  ASSERT_TRUE(external_text_field.isFirstResponder);

  [coordinator_ dismissAssistantContainerAnimated:YES completion:nil];

  EXPECT_TRUE(external_text_field.isFirstResponder);
  [external_text_field resignFirstResponder];
}

}  // namespace
