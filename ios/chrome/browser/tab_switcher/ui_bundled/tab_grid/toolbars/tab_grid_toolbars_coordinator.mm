// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_toolbars_coordinator.h"

#import <ostream>

#import "base/check.h"
#import "components/feature_engagement/public/feature_constants.h"
#import "ios/chrome/browser/bubble/ui_bundled/bubble_view_controller_presenter.h"
#import "ios/chrome/browser/feature_engagement/model/tracker_factory.h"
#import "ios/chrome/browser/first_run/guided_tour/coordinator/guided_tour_bubble_coordinator.h"
#import "ios/chrome/browser/shared/coordinator/layout_guide/layout_guide_util.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/page_action_menu_commands.h"
#import "ios/chrome/browser/shared/public/commands/tab_grid_toolbar_commands.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/grid/grid_toolbars_mutator.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_bottom_toolbar.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_page_control.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_toolbars_main_tab_grid_delegate.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_toolbars_mediator.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_top_toolbar.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_vertical_sidebar_view_controller.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ui/base/l10n/l10n_util_mac.h"

@interface TabGridToolbarsCoordinator () <TabGridToolbarCommands>
@end

@implementation TabGridToolbarsCoordinator {
  // Mediator of all tab grid toolbars.
  TabGridToolbarsMediator* _mediator;
  // Coordinator for the first step of the guided tour.
  GuidedTourBubbleCoordinator* _guidedTourBubbleCoordinator;
}

- (void)start {
  Browser* browser = self.browser;
  CHECK_EQ(browser->type(), Browser::Type::kRegular);

  _mediator =
      [[TabGridToolbarsMediator alloc] initWithModeHolder:self.modeHolder];

  [self setupTopToolbar];
  [self setupBottomToolbar];
  self.verticalSidebarViewController =
      [[TabGridVerticalSidebarViewController alloc] init];

  _mediator.topToolbarConsumer = self.topToolbar;
  _mediator.bottomToolbarConsumer = self.bottomToolbar;
  _mediator.verticalSidebarConsumer = self.verticalSidebarViewController;
  _mediator.webStateList = browser->GetWebStateList();

  [browser->GetCommandDispatcher()
      startDispatchingToTarget:self
                   forProtocol:@protocol(TabGridToolbarCommands)];
}

- (void)stop {
  [_mediator disconnect];
  _mediator = nil;

  [_guidedTourBubbleCoordinator stop];
  _guidedTourBubbleCoordinator = nil;

  [self.browser->GetCommandDispatcher() stopDispatchingToTarget:self];
}

#pragma mark - Property Implementation.

- (id<GridToolbarsMutator>)toolbarsMutator {
  CHECK(_mediator)
      << "TabGridToolbarsCoordinator's -start should be called before.";
  return _mediator;
}

#pragma mark - TabGridToolbarCommands

- (void)showSavedTabGroupIPH {
  feature_engagement::Tracker* tracker =
      feature_engagement::TrackerFactory::GetForProfile(self.profile);
  if (!tracker->WouldTriggerHelpUI(
          feature_engagement::kIPHiOSSavedTabGroupClosed)) {
    return;
  }

  UIViewController* baseViewController = self.baseViewController;
  UIView* baseView = baseViewController.view;
  // The tip is placed in window coordinates.
  UIWindow* window = baseView.window;
  if (!window) {
    return;
  }

  // Point up at the page control, unless it floats at the bottom of the screen
  // (iPhone Duo folded).
  TabGridTopToolbar* topToolbar = self.topToolbar;
  CGRect lastSegmentFrame = [topToolbar.pageControl lastSegmentFrame];
  BOOL pointDown =
      CGRectGetMidY(lastSegmentFrame) > CGRectGetMidY(window.bounds);
  CGPoint anchorPoint =
      CGPointMake(CGRectGetMidX(lastSegmentFrame),
                  pointDown ? CGRectGetMinY(lastSegmentFrame)
                            : CGRectGetMaxY(lastSegmentFrame));

  NSString* IPHTitle =
      l10n_util::GetNSString(IDS_IOS_TAB_GRID_SAVED_TAB_GROUPS);
  __weak __typeof(self) weakSelf = self;
  BubbleViewControllerPresenter* presenter =
      [[BubbleViewControllerPresenter alloc]
               initWithText:IPHTitle
                      title:nil
             arrowDirection:pointDown ? BubbleArrowDirectionDown
                                      : BubbleArrowDirectionUp
                  alignment:BubbleAlignmentCenter
                 bubbleType:BubbleViewTypeDefault
            pageControlPage:BubblePageControlPageNone
          dismissalCallback:^(IPHDismissalReasonType reason) {
            [weakSelf savedTabGroupIPHDismissed];
          }];

  if (![presenter canPresentInView:baseView anchorPoint:anchorPoint] ||
      !tracker->ShouldTriggerHelpUI(
          feature_engagement::kIPHiOSSavedTabGroupClosed)) {
    return;
  }

  [topToolbar highlightPageControlItem:TabGridPageTabGroups];
  [presenter presentInViewController:baseViewController
                         anchorPoint:anchorPoint];
}

- (void)showGuidedTourIncognitoStepWithDismissalCompletion:
    (ProceduralBlock)completion {
  [self.topToolbar highlightPageControlItem:TabGridPageIncognitoTabs];
  __weak __typeof(self) weakSelf = self;
  ProceduralBlock completionBlock = ^{
    [weakSelf guidedTourStepCompletedForCompletion:completion];
  };
  _guidedTourBubbleCoordinator = [[GuidedTourBubbleCoordinator alloc]
            initWithStep:GuidedTourStep::kTabGridIncognito
      baseViewController:self.baseViewController
                 browser:self.browser
         completionBlock:completionBlock];
  [_guidedTourBubbleCoordinator start];
}

- (void)showGuidedTourTabGroupStepWithDismissalCompletion:
    (ProceduralBlock)completion {
  [self.topToolbar highlightPageControlItem:TabGridPageTabGroups];
  __weak __typeof(self) weakSelf = self;
  ProceduralBlock completionBlock = ^{
    [weakSelf guidedTourStepCompletedForCompletion:completion];
  };
  _guidedTourBubbleCoordinator = [[GuidedTourBubbleCoordinator alloc]
            initWithStep:GuidedTourStep::kTabGridTabGroup
      baseViewController:self.baseViewController
                 browser:self.browser
         completionBlock:completionBlock];
  [_guidedTourBubbleCoordinator start];
}

- (void)hideTabGridToolbarGuidedTour {
  [self.topToolbar resetLastPageControlHighlight];
  [_guidedTourBubbleCoordinator stop];
  _guidedTourBubbleCoordinator = nil;
}

#pragma mark - Private

// Handles the completion of a guided tour step.
- (void)guidedTourStepCompletedForCompletion:(ProceduralBlock)completion {
  [self.topToolbar resetLastPageControlHighlight];
  [_guidedTourBubbleCoordinator stop];
  _guidedTourBubbleCoordinator = nil;
  if (completion) {
    completion();
  }
}

// Callback for when the saved tab group IPH is dismissed.
- (void)savedTabGroupIPHDismissed {
  [self.topToolbar resetLastPageControlHighlight];
  feature_engagement::Tracker* tracker =
      feature_engagement::TrackerFactory::GetForProfile(self.profile);
  tracker->Dismissed(feature_engagement::kIPHiOSSavedTabGroupClosed);
}

// Configures the top toolbar.
- (void)setupTopToolbar {
  // In iOS 13+, constraints break if the UIToolbar is initialized with a null
  // or zero rect frame. An arbitrary non-zero frame fixes this issue.
  TabGridTopToolbar* topToolbar = [[TabGridTopToolbar alloc]
      initWithLayoutGuideCenter:LayoutGuideCenterForScene(self.sceneState)];
  topToolbar.layoutState = self.sceneState.layoutState;
  self.topToolbar = topToolbar;
  topToolbar.translatesAutoresizingMaskIntoConstraints = NO;
  [topToolbar setSearchBarDelegate:self.searchDelegate];

  // Configure and initialize the page control.
  [topToolbar.pageControl addTarget:self
                             action:@selector(pageControlChangedValue:)
                   forControlEvents:UIControlEventValueChanged];
  [topToolbar.pageControl addTarget:self
                             action:@selector(pageControlChangedPageByDrag:)
                   forControlEvents:TabGridPageChangeByDragEvent];
  [topToolbar.pageControl addTarget:self
                             action:@selector(pageControlChangedPageByTap:)
                   forControlEvents:TabGridPageChangeByTapEvent];
}

- (void)setupBottomToolbar {
  TabGridBottomToolbar* bottomToolbar = [[TabGridBottomToolbar alloc] init];
  bottomToolbar.layoutState = self.sceneState.layoutState;
  self.bottomToolbar = bottomToolbar;
  bottomToolbar.translatesAutoresizingMaskIntoConstraints = NO;
}

#pragma mark - Control actions

- (void)pageControlChangedValue:(id)sender {
  [self.toolbarTabGridDelegate pageControlChangedValue:sender];
}

- (void)pageControlChangedPageByDrag:(id)sender {
  [self.toolbarTabGridDelegate pageControlChangedPageByDrag:sender];
}

- (void)pageControlChangedPageByTap:(id)sender {
  [self.toolbarTabGridDelegate pageControlChangedPageByTap:sender];
}

@end
