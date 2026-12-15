// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/side_swipe/ui_bundled/side_swipe_coordinator.h"

#import "components/feature_engagement/public/tracker.h"
#import "ios/chrome/browser/feature_engagement/model/tracker_factory.h"
#import "ios/chrome/browser/fullscreen/model/fullscreen_browser_agent.h"
#import "ios/chrome/browser/lens_overlay/model/lens_overlay_tab_helper.h"
#import "ios/chrome/browser/lens_overlay/public/lens_overlay_availability.h"
#import "ios/chrome/browser/shared/coordinator/layout_guide/layout_guide_util.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/fullscreen_commands.h"
#import "ios/chrome/browser/shared/public/commands/help_commands.h"
#import "ios/chrome/browser/shared/public/commands/page_side_swipe_commands.h"
#import "ios/chrome/browser/shared/ui/util/rtl_geometry.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/browser/side_swipe/ui_bundled/card_swipe_view_delegate.h"
#import "ios/chrome/browser/side_swipe/ui_bundled/side_swipe_consumer.h"
#import "ios/chrome/browser/side_swipe/ui_bundled/side_swipe_mediator.h"
#import "ios/chrome/browser/side_swipe/ui_bundled/side_swipe_ui_controller.h"
#import "ios/chrome/browser/side_swipe/ui_bundled/side_swipe_ui_controller_delegate.h"
#import "ios/chrome/browser/snapshots/model/snapshot_browser_agent.h"

@interface SideSwipeCoordinator () <PageSideSwipeCommands>

@end

@implementation SideSwipeCoordinator {
  SideSwipeMediator* _sideSwipeMediator;
  SideSwipeUIController* _sideSwipeUIController;
}

- (void)start {
  Browser* browser = self.browser;
  WebStateList* webStateList = browser->GetWebStateList();

  feature_engagement::Tracker* engagementTracker =
      feature_engagement::TrackerFactory::GetForProfile(self.profile);
  _sideSwipeMediator =
      [[SideSwipeMediator alloc] initWithWebStateList:webStateList];
  _sideSwipeMediator.engagementTracker = engagementTracker;
  _sideSwipeMediator.helpHandler =
      HandlerForProtocol(browser->GetCommandDispatcher(), HelpCommands);

  FullscreenBrowserAgent* fullscreenBrowserAgent =
      FullscreenBrowserAgent::FromBrowser(browser);
  SnapshotBrowserAgent* snapshotBrowserAgent =
      SnapshotBrowserAgent::FromBrowser(browser);
  _sideSwipeUIController = [[SideSwipeUIController alloc]
      initWithFullscreenBrowserAgent:fullscreenBrowserAgent
                        webStateList:webStateList
                snapshotBrowserAgent:snapshotBrowserAgent];

  _sideSwipeUIController.fullscreenHandler =
      HandlerForProtocol(browser->GetCommandDispatcher(), FullscreenCommands);
  _sideSwipeUIController.layoutGuideCenter =
      LayoutGuideCenterForBrowser(self.browser);
  _sideSwipeUIController.toolbarInteractionHandler =
      self.toolbarInteractionHandler;
  _sideSwipeUIController.toolbarSnapshotProvider = self.toolbarSnapshotProvider;
  _sideSwipeUIController.mutator = _sideSwipeMediator;
  _sideSwipeUIController.navigationDelegate = _sideSwipeMediator;
  _sideSwipeUIController.tabsDelegate = _sideSwipeMediator;
  _sideSwipeUIController.cardSwipeViewDelegate = self.cardSwipeViewDelegate;
  [_sideSwipeUIController
      setSideSwipeUIControllerDelegate:_sideSwipeUIControllerDelegate];
  _sideSwipeMediator.consumer = _sideSwipeUIController;

  [self.browser->GetCommandDispatcher()
      startDispatchingToTarget:self
                   forProtocol:@protocol(PageSideSwipeCommands)];
}

- (void)stop {
  [self.browser->GetCommandDispatcher() stopDispatchingToTarget:self];

  [_sideSwipeMediator disconnect];
  [_sideSwipeUIController disconnect];
  _sideSwipeMediator = nil;
}

- (void)stopActiveSideSwipeAnimation {
  [_sideSwipeUIController stopSideSwipeAnimation];
}

- (void)addHorizontalGesturesToView:(UIView*)view {
  [_sideSwipeUIController addHorizontalGesturesToView:view];
}

- (void)setEnabled:(BOOL)enabled {
  [_sideSwipeUIController setEnabled:enabled];
}

- (BOOL)swipeInProgress {
  return [_sideSwipeUIController isSideSwipeInProgress];
}

- (void)setSwipeInProgress:(BOOL)inSwipe {
  [_sideSwipeUIController setInSwipe:inSwipe];
}

- (void)setSideSwipeUIControllerDelegate:
    (id<SideSwipeUIControllerDelegate>)sideSwipeUIControllerDelegate {
  [_sideSwipeUIController
      setSideSwipeUIControllerDelegate:sideSwipeUIControllerDelegate];
  _sideSwipeUIControllerDelegate = sideSwipeUIControllerDelegate;
}

- (void)setToolbarSnapshotProvider:
    (id<SideSwipeToolbarSnapshotProviding>)toolbarSnapshotProvider {
  _toolbarSnapshotProvider = toolbarSnapshotProvider;
  [_sideSwipeUIController setToolbarSnapshotProvider:toolbarSnapshotProvider];
}

- (void)setToolbarInteractionHandler:
    (id<SideSwipeToolbarInteracting>)toolbarInteractionHandler {
  _toolbarInteractionHandler = toolbarInteractionHandler;
  [_sideSwipeUIController
      setToolbarInteractionHandler:toolbarInteractionHandler];
}

- (void)setCardSwipeViewDelegate:
    (id<CardSwipeViewDelegate>)cardSwipeViewDelegate {
  _cardSwipeViewDelegate = cardSwipeViewDelegate;
  [_sideSwipeUIController setCardSwipeViewDelegate:cardSwipeViewDelegate];
}

- (void)animatePageSideSwipeInDirection:
    (UISwipeGestureRecognizerDirection)direction {
  [_sideSwipeUIController animateSwipe:SwipeType::CHANGE_PAGE
                           inDirection:direction];
}

#pragma mark - PageSideSwipeCommands

- (void)updateEdgeSwipePrecedenceForActiveWebState {
  [_sideSwipeMediator updateEdgeSwipePrecedenceForActiveWebState];
}

- (BOOL)navigateBackWithSideSwipeAnimationIfNeeded {
  if (![self shouldNavigateBackWithSideSwipeAnimation]) {
    return NO;
  }

  [self animatePageSideSwipeInDirection:
            UseRTLLayout() ? UISwipeGestureRecognizerDirectionLeft
                           : UISwipeGestureRecognizerDirectionRight];

  return YES;
}

- (void)prepareForSlideInDirection:(UISwipeGestureRecognizerDirection)direction
                     snapshotImage:(UIImage*)snapshotImage {
  [_sideSwipeUIController prepareForSlideInDirection:direction
                                       snapshotImage:snapshotImage];
}

- (void)slideToCenterAnimated {
  [_sideSwipeUIController slideToCenterAnimated];
}

#pragma mark - Private

// Determines if a navigation back should use a side swipe animation, typically
// for features like Lens Overlay.
- (BOOL)shouldNavigateBackWithSideSwipeAnimation {
  return [self navigatingBackToLensOverlay];
}

// Checks if the user is navigating back to the Lens Overlay.
- (BOOL)navigatingBackToLensOverlay {
  if (!IsLensOverlaySameTabNavigationEnabled(self.profile->GetPrefs()) ||
      IsCompactHeight(self.baseViewController)) {
    return NO;
  }

  if (!self.browser || !self.browser->GetWebStateList()) {
    return NO;
  }

  WebStateList* webStateList = self.browser->GetWebStateList();

  if (!webStateList->GetActiveWebState()) {
    return NO;
  }

  LensOverlayTabHelper* lensOverlayTabHelper =
      LensOverlayTabHelper::FromWebState(webStateList->GetActiveWebState());

  return lensOverlayTabHelper &&
         lensOverlayTabHelper->IsLensOverlayInvokedOnMostRecentBackItem();
}

@end
