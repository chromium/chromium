// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/fullscreen/ui_bundled/test/fullscreen_app_interface.h"

#import <algorithm>
#import <cmath>

#import "base/apple/foundation_util.h"
#import "ios/chrome/browser/fullscreen/coordinator/fullscreen_mediator.h"
#import "ios/chrome/browser/fullscreen/ui_bundled/fullscreen_controller.h"
#import "ios/chrome/browser/shared/coordinator/layout_guide/layout_guide_util.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/fullscreen_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/util/layout_guide_names.h"
#import "ios/chrome/browser/shared/ui/util/util_swift.h"
#import "ios/chrome/test/app/chrome_test_util.h"
#import "ios/chrome/test/app/tab_test_util.h"
#import "ios/testing/earl_grey/earl_grey_app.h"
#import "ios/web/common/uikit_ui_util.h"
#import "ios/web/public/ui/crw_web_view_proxy.h"
#import "ios/web/public/ui/crw_web_view_scroll_view_proxy.h"
#import "ios/web/public/web_state.h"

namespace {

// Touch injection parameters for `dragWithoutDecelerationInDirection:amount:`.
constexpr CGFloat kStepDistance = 3.0;
constexpr int kMaxMoveSteps = 100;
constexpr int kHoldSteps = 10;
// Timeout for `GREYSyntheticEvents` touch injection.
constexpr NSTimeInterval kTouchTimeout = 10.0;

// Returns the underlying `UIScrollView` for the active web state, or `nil` if
// unavailable.
UIScrollView* ActiveWebStateScrollView() {
  web::WebState* web_state = chrome_test_util::GetCurrentWebState();
  if (!web_state) {
    return nil;
  }
  return base::apple::ObjCCast<UIScrollView>(
      web_state->GetWebViewProxy().scrollViewProxy.panGestureRecognizer.view);
}

}  // namespace

@implementation FullscreenAppInterface

+ (UIEdgeInsets)currentViewportInsets {
  web::WebState* webState = chrome_test_util::GetCurrentWebState();
  if (!webState) {
    return UIEdgeInsetsZero;
  }

  if (IsFullscreenRefactoringEnabled()) {
    return webState->GetWebViewProxy().obscuredInsets;
  }

  Browser* browser = chrome_test_util::GetCurrentBrowser();
  if (!browser) {
    return UIEdgeInsetsZero;
  }
  FullscreenController* fullscreenController =
      FullscreenController::FromBrowser(browser);
  if (!fullscreenController) {
    return UIEdgeInsetsZero;
  }
  return fullscreenController->GetCurrentViewportInsets();
}

+ (UIEdgeInsets)currentWindowSafeArea {
  UIWindow* keyWindow = GetAnyKeyWindow();
  return keyWindow ? keyWindow.safeAreaInsets : UIEdgeInsetsZero;
}

+ (CGFloat)currentWindowHeight {
  UIWindow* keyWindow = GetAnyKeyWindow();
  return keyWindow ? CGRectGetHeight(keyWindow.bounds) : 0.0;
}

+ (BOOL)isFullscreenRefactoringEnabled {
  return IsFullscreenRefactoringEnabled();
}

+ (BOOL)isScrolledToBottom {
  web::WebState* webState = chrome_test_util::GetCurrentWebState();
  Browser* browser = chrome_test_util::GetCurrentBrowser();
  if (!webState || !browser) {
    return NO;
  }

  CRWWebViewScrollViewProxy* scrollViewProxy =
      webState->GetWebViewProxy().scrollViewProxy;
  UIEdgeInsets maxInsets = [self currentViewportInsets];
  if (!IsFullscreenRefactoringEnabled()) {
    FullscreenController* fullscreenController =
        FullscreenController::FromBrowser(browser);
    if (fullscreenController) {
      maxInsets = fullscreenController->GetMaxViewportInsets();
    }
  }
  // Before WebKit commits the tall page's layout to `contentSize`,
  // `contentSize.height` can be 0 or equal to the initial screen height
  // (`<= frame.size.height + maxInsets.top + maxInsets.bottom`), which
  // disables FullscreenModel for short content. Treat the page as scrolled to
  // the bottom until the scrollable content height is committed.
  if (scrollViewProxy.contentSize.height <=
      scrollViewProxy.frame.size.height + maxInsets.top + maxInsets.bottom) {
    return YES;
  }
  if (scrollViewProxy.contentOffset.y <= 0) {
    return NO;
  }

  if (IsFullscreenRefactoringEnabled()) {
    id target = [browser->GetCommandDispatcher()
        forwardingTargetForSelector:@selector(exitForceFullscreenWithTrigger:)];
    FullscreenMediator* mediator =
        base::apple::ObjCCast<FullscreenMediator>(target);
    return [mediator isScrolledToBottomForTesting];
  }

  FullscreenController* fullscreenController =
      FullscreenController::FromBrowser(browser);
  if (!fullscreenController) {
    return NO;
  }
  return fullscreenController->IsScrolledToBottomForTesting();
}

+ (BOOL)shouldScrollToTopOnStatusBarTap {
  UIScrollView* scrollView = ActiveWebStateScrollView();
  if (!scrollView ||
      ![scrollView.delegate
          respondsToSelector:@selector(scrollViewShouldScrollToTop:)]) {
    return NO;
  }
  return [scrollView.delegate scrollViewShouldScrollToTop:scrollView];
}

+ (CGFloat)secondaryToolbarTopInWindow {
  Browser* browser = chrome_test_util::GetCurrentBrowser();
  if (!browser) {
    return 0.0;
  }
  UIView* secondaryToolbar = [LayoutGuideCenterForBrowser(browser)
      referencedViewUnderName:kSecondaryToolbarGuide];
  if (!secondaryToolbar || !secondaryToolbar.window) {
    return 0.0;
  }
  return [secondaryToolbar convertRect:secondaryToolbar.bounds
                                toView:secondaryToolbar.window]
      .origin.y;
}

+ (CGFloat)webViewContentOffsetY {
  UIScrollView* scrollView = ActiveWebStateScrollView();
  return scrollView ? scrollView.contentOffset.y : NAN;
}

+ (id<GREYAction>)scrubVerticalScrollbarDown:(BOOL)down {
  return [GREYActionBlock
      actionWithName:(down ? @"Scrub vertical scrollbar down"
                           : @"Scrub vertical scrollbar up")
         constraints:grey_kindOfClass([UIScrollView class])
        performBlock:^(UIScrollView* scrollView,
                       NSError* __strong* errorOrNil) {
          UIWindow* window = scrollView.window;
          UIEdgeInsets insets = scrollView.verticalScrollIndicatorInsets;
          if (scrollView.automaticallyAdjustsScrollIndicatorInsets) {
            UIEdgeInsets adjusted = scrollView.adjustedContentInset;
            insets.top += adjusted.top;
            insets.bottom += adjusted.bottom;
            insets.left += adjusted.left;
            insets.right += adjusted.right;
          }
          UIEdgeInsets safeArea = scrollView.safeAreaInsets;
          insets.top = std::max(insets.top, safeArea.top);
          insets.bottom = std::max(insets.bottom, safeArea.bottom);
          insets.left = std::max(insets.left, safeArea.left);
          insets.right = std::max(insets.right, safeArea.right);
          CGRect trackRect = window
                                 ? UIEdgeInsetsInsetRect(
                                       [scrollView convertRect:scrollView.bounds
                                                        toView:window],
                                       insets)
                                 : CGRectZero;

          CGFloat contentHeight = scrollView.contentSize.height;
          CGFloat scrollableRange = contentHeight +
                                    scrollView.adjustedContentInset.top +
                                    scrollView.adjustedContentInset.bottom -
                                    CGRectGetHeight(scrollView.bounds);
          if (!window || CGRectIsEmpty(trackRect) || contentHeight <= 0.0 ||
              scrollableRange <= 0.0) {
            if (errorOrNil) {
              *errorOrNil = [NSError
                  errorWithDomain:@"FullscreenAppInterface"
                             code:0
                         userInfo:@{
                           @"Failure Reason" :
                               @"Scroll view is unavailable or not scrollable."
                         }];
            }
            return NO;
          }

          [scrollView flashScrollIndicators];

          constexpr CGFloat kMinThumbHeight = 36.0;
          constexpr CGFloat kIndicatorEdgeOffset = 4.5;
          CGFloat trackHeight = CGRectGetHeight(trackRect);
          CGFloat thumbHeight =
              std::clamp(trackHeight * (trackHeight / contentHeight),
                         std::min(kMinThumbHeight, trackHeight), trackHeight);
          CGFloat fraction = std::clamp((scrollView.contentOffset.y +
                                         scrollView.adjustedContentInset.top) /
                                            scrollableRange,
                                        0.0, 1.0);
          bool isRTL = scrollView.effectiveUserInterfaceLayoutDirection ==
                       UIUserInterfaceLayoutDirectionRightToLeft;
          CGPoint start = CGPointMake(
              isRTL ? CGRectGetMinX(trackRect) + kIndicatorEdgeOffset
                    : CGRectGetMaxX(trackRect) - kIndicatorEdgeOffset,
              CGRectGetMinY(trackRect) +
                  fraction * (trackHeight - thumbHeight) + thumbHeight / 2.0);
          // Target 75% down / 25% up to stay clear of overscroll bounce.
          CGPoint end =
              CGPointMake(start.x, CGRectGetMinY(trackRect) +
                                       trackHeight * (down ? 0.75 : 0.25));

          // Hold ~0.5s (25/75 steps of 1.5s) on the thumb to engage UIKit's
          // scrollbar grab, drag across the track, then hold stationary so
          // `UIScrollView` ends dragging without deceleration.
          constexpr int kLongPressSteps = 25;
          constexpr int kDragSteps = 35;
          constexpr int kEndHoldSteps = 15;
          NSMutableArray<NSValue*>* path = [NSMutableArray
              arrayWithCapacity:kLongPressSteps + kDragSteps + kEndHoldSteps];
          for (int i = 0; i < kLongPressSteps; ++i) {
            [path addObject:[NSValue valueWithCGPoint:start]];
          }
          for (int i = 1; i <= kDragSteps; ++i) {
            CGFloat t = static_cast<CGFloat>(i) / kDragSteps;
            [path addObject:[NSValue
                                valueWithCGPoint:CGPointMake(
                                                     start.x,
                                                     start.y + t * (end.y -
                                                                    start.y))]];
          }
          for (int i = 0; i < kEndHoldSteps; ++i) {
            [path addObject:[NSValue valueWithCGPoint:end]];
          }
          [GREYSyntheticEvents touchAlongPath:path
                             relativeToWindow:window
                                  forDuration:1.5
                                      timeout:kTouchTimeout];

          // Drain the main runloop briefly so UIKit finishes scroll tracking
          // teardown and pops `UITrackingRunLoopMode` before returning to
          // EarlGrey's `GREYRunLoopSpinner`.
          CFAbsoluteTime trackingDeadline = CFAbsoluteTimeGetCurrent() + 1.0;
          while ((scrollView.isTracking || scrollView.isDragging ||
                  scrollView.isDecelerating) &&
                 CFAbsoluteTimeGetCurrent() < trackingDeadline) {
            CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.01, false);
          }
          CFAbsoluteTime settleDeadline = CFAbsoluteTimeGetCurrent() + 0.15;
          while (CFAbsoluteTimeGetCurrent() < settleDeadline) {
            CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.01, false);
          }
          return YES;
        }];
}

+ (id<GREYAction>)dragWithoutDecelerationInDirection:(GREYDirection)direction
                                              amount:(CGFloat)amount {
  return [GREYActionBlock
      actionWithName:[NSString
                         stringWithFormat:@"Drag without deceleration %ld %f",
                                          static_cast<long>(direction), amount]
         constraints:nil
        performBlock:^(UIView* element, NSError* __strong* errorOrNil) {
          UIWindow* window = [element window];
          if (window == nil) {
            NSString* errorDescription = [NSString
                stringWithFormat:
                    @"Cannot drag on this view as it has no window and "
                    @"isn't a window itself:\n%@",
                    [element grey_description]];
            *errorOrNil = [NSError
                errorWithDomain:@"No window available"
                           code:0
                       userInfo:@{@"Failure Reason" : (errorDescription)}];
            return NO;
          }
          CGFloat unitX = 0;
          CGFloat unitY = 0;
          switch (direction) {
            case kGREYDirectionDown:
              unitY = 1.0;
              break;
            case kGREYDirectionUp:
              unitY = -1.0;
              break;
            case kGREYDirectionLeft:
              unitX = -1.0;
              break;
            case kGREYDirectionRight:
              unitX = 1.0;
              break;
          }
          CGRect accessibilityFrame = element.accessibilityFrame;
          CGPoint startPoint = CGPointMake(CGRectGetMidX(accessibilityFrame),
                                           CGRectGetMidY(accessibilityFrame));
          CGPoint currentPoint = startPoint;

          UIScrollView* scrollView =
              base::apple::ObjCCast<UIScrollView>(element);
          const CGPoint initialOffset =
              scrollView ? scrollView.contentOffset : CGPointZero;
          web::WebState* webState = chrome_test_util::GetCurrentWebState();
          UIView* webStateView = webState ? webState->GetView() : nil;
          const CGFloat initialWebStateViewOriginY =
              webStateView ? webStateView.frame.origin.y : 0.0;
          UIView* scrollViewSuperview = scrollView ? scrollView.superview : nil;
          const CGFloat initialScrollViewSuperviewOriginY =
              scrollViewSuperview ? scrollViewSuperview.frame.origin.y : 0.0;

          GREYSyntheticEvents* eventGenerator =
              [[GREYSyntheticEvents alloc] init];
          [eventGenerator beginTouchAtPoint:currentPoint
                           relativeToWindow:window
                          immediateDelivery:YES
                                    timeout:kTouchTimeout];

          for (int step = 0; step < kMaxMoveSteps; ++step) {
            CGFloat progressedDistance = 0;
            if (scrollView) {
              progressedDistance =
                  std::fabs(scrollView.contentOffset.x - initialOffset.x) +
                  std::fabs(scrollView.contentOffset.y - initialOffset.y);
              if (webStateView) {
                progressedDistance += std::fabs(webStateView.frame.origin.y -
                                                initialWebStateViewOriginY);
              }
              if (scrollViewSuperview && scrollViewSuperview != webStateView) {
                progressedDistance +=
                    std::fabs(scrollViewSuperview.frame.origin.y -
                              initialScrollViewSuperviewOriginY);
              }
            } else {
              progressedDistance = std::hypot(currentPoint.x - startPoint.x,
                                              currentPoint.y - startPoint.y);
            }
            if (progressedDistance >= amount) {
              break;
            }
            currentPoint.x += unitX * kStepDistance;
            currentPoint.y += unitY * kStepDistance;
            [eventGenerator continueTouchAtPoint:currentPoint
                               immediateDelivery:YES
                                         timeout:kTouchTimeout];
          }

          // Hold stationary at the final touch point so pan velocity decays to
          // zero before lifting the finger.
          for (int i = 0; i < kHoldSteps; ++i) {
            [eventGenerator continueTouchAtPoint:currentPoint
                               immediateDelivery:YES
                                         timeout:kTouchTimeout];
          }
          [eventGenerator endTouchWithTimeout:kTouchTimeout];
          return YES;
        }];
}

@end
