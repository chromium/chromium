// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/test/earl_grey/chrome_multitasking_test_util.h"

#import <XCTest/XCTest.h>

#import <algorithm>

#import "base/functional/function_ref.h"
#import "base/notreached.h"
#import "base/test/ios/wait_util.h"
#import "base/time/time.h"
#import "ios/chrome/test/earl_grey/chrome_earl_grey.h"
#import "ios/testing/earl_grey/earl_grey_test.h"

namespace {

NSString* const kSpringboardBundleIdentifier = @"com.apple.springboard";

constexpr base::TimeDelta kDragDuration = base::Milliseconds(500);
// Press/hold durations for title-bar window moves: short press avoids
// triggering long-press menus while holding briefly before lift prevents
// momentum fling past the target coordinate.
constexpr base::TimeDelta kMovePressDuration = base::Milliseconds(200);
constexpr base::TimeDelta kMoveHoldDuration = base::Milliseconds(300);
// Shorter timeout for initial fullscreen-snap attempts before running the next
// fallback gesture.
constexpr base::TimeDelta kFullscreenSnapTimeout = base::Seconds(3);
// Vertical offset (in points) from the window's top edge to the center of its
// top chrome/title bar, above NTP controls and inside the tab-strip bar.
constexpr CGFloat kTitleBarVerticalOffset = 20.0;
// Normalized destination for dragging the bottom-left corner inwards to reach
// compact width (375pt) across all iPad sizes, including 13-inch iPads (1032pt
// wide), while shrinking height enough to clear the software keyboard.
constexpr CGFloat kCompactResizeDestinationX = 0.55;
constexpr CGFloat kCompactResizeDestinationY = 0.65;
// Threshold distinguishing compact windows (~36-50% of portrait iPad width)
// from regular-width windows (~80-96%) so already-compact windows skip resize.
constexpr CGFloat kMaxCompactWidthFraction = 0.55;
// Horizontal midpoint thresholds verifying a window sits on the left or right
// half rather than centered (~0.50), accepting both floating (0.22/0.78) and
// half-screen tiled (0.25/0.75) positions.
constexpr CGFloat kLeftSideMaxMidXFraction = 0.38;
constexpr CGFloat kRightSideMinMidXFraction = 0.62;
// Normalized screen coordinates for side-by-side placement: X leaves a gap
// between two 375pt windows even on 820pt iPads without hitting edge-tiling
// zones, and Y sits just below the status bar (avoiding top-edge fullscreen
// snap) while keeping the window well above the software keyboard.
constexpr CGFloat kLeftSideTargetX = 0.22;
constexpr CGFloat kRightSideTargetX = 0.78;
constexpr CGFloat kSideBySideTargetY = 0.06;
// Upper-portion threshold separating windows placed near the top (~0.04) from
// centered prominent windows (~0.32) that could overlap the software keyboard.
constexpr CGFloat kUpperHalfMaxMinYFraction = 0.25;
// Horizontal grab point on the top title bar that avoids both the top-left
// traffic-light pill and a single tab + new-tab button in regular-width mode.
constexpr CGFloat kFullscreenTitleBarGrabX = 0.75;
// Safety clamp keeping the top-left fallback drag destination inside the right
// edge of the screen.
constexpr CGFloat kMaxFallbackDestinationXFraction = 0.9;

using base::test::ios::kWaitForUIElementTimeout;

// Returns the normalized screen X coordinate for positioning a window on
// `side`.
CGFloat TargetXForWindowSide(ChromeMultitaskingWindowSide side) {
  switch (side) {
    case ChromeMultitaskingWindowSide::kLeft:
      return kLeftSideTargetX;
    case ChromeMultitaskingWindowSide::kRight:
      return kRightSideTargetX;
  }
  NOTREACHED();
}

// Returns YES if `frame` is positioned in the upper portion of `screen_frame`
// on the requested `side`.
BOOL IsWindowPositionedOnSide(CGRect frame,
                              CGRect screen_frame,
                              ChromeMultitaskingWindowSide side) {
  if (CGRectGetMinY(frame) >=
      CGRectGetHeight(screen_frame) * kUpperHalfMaxMinYFraction) {
    return NO;
  }
  const CGFloat mid_x = CGRectGetMidX(frame);
  switch (side) {
    case ChromeMultitaskingWindowSide::kLeft:
      return mid_x < CGRectGetWidth(screen_frame) * kLeftSideMaxMidXFraction;
    case ChromeMultitaskingWindowSide::kRight:
      return mid_x > CGRectGetWidth(screen_frame) * kRightSideMinMidXFraction;
  }
  NOTREACHED();
}

// Drags `window`'s bottom-left corner inwards far enough to trigger compact
// width across all iPad screen sizes (including 13-inch iPads).
void DragBottomLeftCornerToCompactWidth(XCUIElement* window) {
  XCUICoordinate* bottom_left_start =
      [window coordinateWithNormalizedOffset:CGVectorMake(0.0, 1.0)];
  XCUICoordinate* drag_destination = [window
      coordinateWithNormalizedOffset:CGVectorMake(kCompactResizeDestinationX,
                                                  kCompactResizeDestinationY)];
  [bottom_left_start pressForDuration:kDragDuration.InSecondsF()
                 thenDragToCoordinate:drag_destination
                         withVelocity:XCUIGestureVelocityDefault
                  thenHoldForDuration:kDragDuration.InSecondsF()];
}

// Drags `window`'s bottom-right corner to `springboard`'s bottom-right corner
// to snap the window back to fullscreen.
void DragBottomRightCornerToScreenBottomRight(XCUIElement* window,
                                              XCUIApplication* springboard) {
  XCUICoordinate* bottom_right_start =
      [window coordinateWithNormalizedOffset:CGVectorMake(1.0, 1.0)];
  XCUICoordinate* screen_bottom_right =
      [springboard coordinateWithNormalizedOffset:CGVectorMake(1.0, 1.0)];
  [bottom_right_start pressForDuration:kDragDuration.InSecondsF()
                  thenDragToCoordinate:screen_bottom_right
                          withVelocity:XCUIGestureVelocityDefault
                   thenHoldForDuration:kDragDuration.InSecondsF()];
}

// Drags `window`'s top title bar from normalized horizontal offset `grab_x`
// (inset vertically by `kTitleBarVerticalOffset`) to `destination`.
void DragTitleBarToCoordinate(XCUIElement* window,
                              CGFloat grab_x,
                              XCUICoordinate* destination) {
  XCUICoordinate* title_bar =
      [[window coordinateWithNormalizedOffset:CGVectorMake(grab_x, 0.0)]
          coordinateWithOffset:CGVectorMake(0.0, kTitleBarVerticalOffset)];
  [title_bar pressForDuration:kMovePressDuration.InSecondsF()
         thenDragToCoordinate:destination
                 withVelocity:XCUIGestureVelocityDefault
          thenHoldForDuration:kMoveHoldDuration.InSecondsF()];
}

// Waits until `window`'s frame satisfies `predicate` and remains unchanged
// across consecutive checks, asserting completion within
// `kWaitForUIElementTimeout`.
void WaitForWindowFrameMatchingCondition(
    XCUIElement* window,
    base::FunctionRef<bool(CGRect)> predicate,
    NSString* condition_name,
    NSString* failure_message) {
  __block CGRect last_frame = CGRectNull;
  GREYCondition* condition = [GREYCondition
      conditionWithName:condition_name
                  block:^BOOL {
                    CGRect current_frame = window.frame;
                    if (!predicate(current_frame)) {
                      last_frame = CGRectNull;
                      return NO;
                    }
                    if (CGRectEqualToRect(last_frame, CGRectNull)) {
                      last_frame = current_frame;
                      return NO;
                    }
                    BOOL stable = CGRectEqualToRect(last_frame, current_frame);
                    last_frame = current_frame;
                    return stable;
                  }];
  GREYAssertTrue(
      [condition waitWithTimeout:kWaitForUIElementTimeout.InSecondsF()], @"%@",
      failure_message);
}

// Waits for `window`'s frame to stabilize by ensuring it does not change across
// consecutive checks. This ensures system-level window resizing animations have
// completed.
void WaitForWindowFrameToStabilize(XCUIElement* window) {
  WaitForWindowFrameMatchingCondition(
      window, +[](CGRect) { return true; },
      @"Wait for window frame to stabilize",
      @"Window frame did not stabilize.");
}

}  // namespace

@implementation ChromeMultitaskingTestUtil

#pragma mark - Public

+ (void)moveToWindowedMode {
  XCUIApplication* app = [[XCUIApplication alloc] init];
  XCUIElement* appWindow = app.windows[@"0"];

  // Drag bottom-right corner inwards to enter Stage Manager windowed mode.
  XCUICoordinate* bottomRightStart =
      [appWindow coordinateWithNormalizedOffset:CGVectorMake(1.0, 1.0)];
  XCUICoordinate* dragDestination =
      [appWindow coordinateWithNormalizedOffset:CGVectorMake(0.85, 0.85)];

  [bottomRightStart pressForDuration:kDragDuration.InSecondsF()
                thenDragToCoordinate:dragDestination
                        withVelocity:XCUIGestureVelocityDefault
                 thenHoldForDuration:kDragDuration.InSecondsF()];

  GREYCondition* isWindowed =
      [GREYCondition conditionWithName:@"Wait for windowed mode"
                                 block:^BOOL {
                                   return [ChromeEarlGrey isWindowedMode];
                                 }];
  GREYAssertTrue(
      [isWindowed waitWithTimeout:kWaitForUIElementTimeout.InSecondsF()],
      @"App did not enter windowed mode.");
  WaitForWindowFrameToStabilize(appWindow);
}

+ (void)resizeWindowToCompact {
  XCUIApplication* app = [[XCUIApplication alloc] init];
  XCUIElement* appWindow = app.windows[@"0"];

  DragBottomLeftCornerToCompactWidth(appWindow);

  GREYCondition* isCompact =
      [GREYCondition conditionWithName:@"Wait for compact width"
                                 block:^BOOL {
                                   return [ChromeEarlGrey isCompactWidth];
                                 }];
  GREYAssertTrue(
      [isCompact waitWithTimeout:kWaitForUIElementTimeout.InSecondsF()],
      @"Window did not transition to compact width.");
  WaitForWindowFrameToStabilize(appWindow);
}

+ (void)resizeWindowToRegular {
  XCUIApplication* springboard = [[XCUIApplication alloc]
      initWithBundleIdentifier:kSpringboardBundleIdentifier];
  XCUIApplication* app = [[XCUIApplication alloc] init];
  XCUIElement* appWindow = app.windows[@"0"];

  // Drag bottom-left corner back to left edge to restore regular width.
  // Note: Avoid dragging to screen bottom-left corner (0.0, 1.0) as it snaps
  // the app back to fullscreen mode.
  XCUICoordinate* newBottomLeft =
      [appWindow coordinateWithNormalizedOffset:CGVectorMake(0.0, 1.0)];
  XCUICoordinate* screenLeftEdge =
      [springboard coordinateWithNormalizedOffset:CGVectorMake(0.0, 0.8)];

  [newBottomLeft pressForDuration:kDragDuration.InSecondsF()
             thenDragToCoordinate:screenLeftEdge
                     withVelocity:XCUIGestureVelocityDefault
              thenHoldForDuration:kDragDuration.InSecondsF()];

  GREYCondition* isRegular =
      [GREYCondition conditionWithName:@"Wait for regular width"
                                 block:^BOOL {
                                   return ![ChromeEarlGrey isCompactWidth];
                                 }];
  GREYAssertTrue(
      [isRegular waitWithTimeout:kWaitForUIElementTimeout.InSecondsF()],
      @"Window did not transition back to regular width.");
  WaitForWindowFrameToStabilize(appWindow);
}

+ (void)moveToFullscreenMode {
  XCUIApplication* springboard = [[XCUIApplication alloc]
      initWithBundleIdentifier:kSpringboardBundleIdentifier];
  XCUIApplication* app = [[XCUIApplication alloc] init];
  XCUIElement* appWindow = app.windows[@"0"];

  GREYCondition* isFullscreen =
      [GREYCondition conditionWithName:@"Wait for fullscreen mode"
                                 block:^BOOL {
                                   return ![ChromeEarlGrey isWindowedMode];
                                 }];

  // Drag bottom-right corner to screen corner to exit Stage Manager back to
  // fullscreen.
  DragBottomRightCornerToScreenBottomRight(appWindow, springboard);

  if ([isFullscreen waitWithTimeout:kFullscreenSnapTimeout.InSecondsF()]) {
    WaitForWindowFrameToStabilize(appWindow);
    return;
  }

  // If the window was previously moved away from the top-left of the screen,
  // dragging only the bottom-right corner leaves a top/left gap instead of
  // snapping to fullscreen. Drag the top title bar to the top-center screen
  // edge to trigger the iPadOS 26+ fullscreen snap. Use
  // `kFullscreenTitleBarGrabX` to avoid both the traffic-light pill and a
  // single tab in regular-width tab strip mode.
  XCUICoordinate* topCenter =
      [springboard coordinateWithNormalizedOffset:CGVectorMake(0.5, 0.0)];
  DragTitleBarToCoordinate(appWindow, kFullscreenTitleBarGrabX, topCenter);

  if ([isFullscreen waitWithTimeout:kFullscreenSnapTimeout.InSecondsF()]) {
    WaitForWindowFrameToStabilize(appWindow);
    return;
  }

  // Final fallback: anchor the window's top-left corner at the screen's
  // top-left (offsetting the destination X by the grab point's distance from
  // the window's left edge) and drag the bottom-right corner to the screen's
  // bottom-right.
  const CGRect currentFrame = appWindow.frame;
  const CGRect screenFrame = springboard.frame;
  const CGFloat destinationX =
      std::min(CGRectGetWidth(currentFrame) * kFullscreenTitleBarGrabX,
               CGRectGetWidth(screenFrame) * kMaxFallbackDestinationXFraction);
  XCUICoordinate* topLeftTarget = [[springboard
      coordinateWithNormalizedOffset:CGVectorMake(0.0, 0.0)]
      coordinateWithOffset:CGVectorMake(destinationX, kTitleBarVerticalOffset)];
  DragTitleBarToCoordinate(appWindow, kFullscreenTitleBarGrabX, topLeftTarget);
  WaitForWindowFrameToStabilize(appWindow);

  DragBottomRightCornerToScreenBottomRight(appWindow, springboard);

  GREYAssertTrue(
      [isFullscreen waitWithTimeout:kWaitForUIElementTimeout.InSecondsF()],
      @"App did not return to fullscreen mode.");
  WaitForWindowFrameToStabilize(appWindow);
}

+ (void)positionWindowWithNumber:(int)windowNumber
                          onSide:(ChromeMultitaskingWindowSide)side {
  BOOL enteredWindowedMode = NO;
  if (windowNumber == 0 && ![ChromeEarlGrey isWindowedMode]) {
    [self moveToWindowedMode];
    enteredWindowedMode = YES;
  }

  XCUIApplication* app = [[XCUIApplication alloc] init];
  NSString* windowID = [NSString stringWithFormat:@"%d", windowNumber];
  XCUIElement* window = app.windows[windowID];
  GREYAssertTrue(
      [window
          waitForExistenceWithTimeout:kWaitForUIElementTimeout.InSecondsF()],
      @"Window %d did not appear.", windowNumber);

  // Wait for any in-flight window creation or layout animation to settle before
  // inspecting `window.frame` (already done when `moveToWindowedMode` just
  // ran).
  if (!enteredWindowedMode) {
    WaitForWindowFrameToStabilize(window);
  }

  XCUIApplication* springboard = [[XCUIApplication alloc]
      initWithBundleIdentifier:kSpringboardBundleIdentifier];
  const CGRect screenFrame = springboard.frame;
  const CGRect initialFrame = window.frame;
  GREYAssertFalse(CGRectIsEmpty(screenFrame) || CGRectIsEmpty(initialFrame),
                  @"Screen or window %d frame is empty.", windowNumber);

  // Ensure the window is compact width so two windows fit side-by-side without
  // overlapping.
  const CGFloat maxCompactWidth =
      CGRectGetWidth(screenFrame) * kMaxCompactWidthFraction;
  if (CGRectGetWidth(initialFrame) > maxCompactWidth) {
    DragBottomLeftCornerToCompactWidth(window);
    WaitForWindowFrameMatchingCondition(
        window,
        [maxCompactWidth](CGRect frame) {
          return CGRectGetWidth(frame) <= maxCompactWidth;
        },
        @"Wait for window width to shrink and stabilize",
        @"Window did not shrink to compact width.");
  }

  if (IsWindowPositionedOnSide(window.frame, screenFrame, side)) {
    return;
  }

  // Drag the center of the window's top title bar to the upper-left or
  // upper-right quadrant, keeping the window both non-overlapping and above
  // the software keyboard.
  const CGFloat targetX = TargetXForWindowSide(side);
  XCUICoordinate* moveDestination = [springboard
      coordinateWithNormalizedOffset:CGVectorMake(targetX, kSideBySideTargetY)];
  DragTitleBarToCoordinate(window, 0.5, moveDestination);

  WaitForWindowFrameMatchingCondition(
      window,
      [screenFrame, side](CGRect frame) {
        return IsWindowPositionedOnSide(frame, screenFrame, side);
      },
      @"Wait for window move to side and stabilize",
      @"Window did not move to target side.");
}

@end
