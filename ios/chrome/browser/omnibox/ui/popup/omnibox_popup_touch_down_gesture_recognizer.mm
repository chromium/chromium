// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/omnibox/ui/popup/omnibox_popup_touch_down_gesture_recognizer.h"

#import <UIKit/UIKit.h>

#import <cmath>

#import "base/apple/foundation_util.h"
#import "base/functional/bind.h"
#import "base/time/time.h"
#import "base/timer/timer.h"
#import "ios/chrome/browser/omnibox/public/omnibox_ui_features.h"

namespace {

// Maximum finger movement (in points) before a touch-down is treated as a
// scroll or drag rather than a stationary tap.
constexpr CGFloat kTouchDownMovementThreshold = 8.0;

// Returns true if `touch` landed on an interactive subview (`UIControl` or
// nested `UIScrollView`) inside `container_view`, such as a trailing button,
// action-in-suggest strip, or carousel.
bool IsTouchInsideInteractiveSubview(UITouch* touch, UIView* container_view) {
  UIView* view = touch.view;
  while (view && view != container_view) {
    if ([view isKindOfClass:[UIControl class]] ||
        [view isKindOfClass:[UIScrollView class]]) {
      return true;
    }
    view = view.superview;
  }
  return false;
}

// Returns a non-scrolling reference view for measuring finger displacement so
// scrolling `view`'s content offset does not mask finger movement.
UIView* ReferenceViewForView(UIView* view) {
  if (view.window) {
    return view.window;
  }
  if (view.superview) {
    return view.superview;
  }
  return view;
}

// Returns true if `phase` represents an active touch still in contact with the
// screen.
bool IsActiveTouchPhase(UITouchPhase phase) {
  return phase == UITouchPhaseBegan || phase == UITouchPhaseMoved ||
         phase == UITouchPhaseStationary;
}

// Returns true if `table_view` is in an idle state where a touch-down can
// safely start or continue tracking a prerender candidate.
bool CanPrerenderInTableView(UITableView* table_view) {
  if (!table_view || table_view.dragging || table_view.decelerating ||
      table_view.editing) {
    return false;
  }
  UIGestureRecognizerState pan_state = table_view.panGestureRecognizer.state;
  return pan_state != UIGestureRecognizerStateBegan &&
         pan_state != UIGestureRecognizerStateChanged;
}

}  // namespace

@implementation OmniboxPopupTouchDownGestureRecognizer {
  // Timer delaying prerender start until the touch stays stationary.
  base::OneShotTimer _timer;
  // The single touch currently being tracked.
  __weak UITouch* _trackedTouch;
  // Non-scrolling reference view in which `_startPoint` was captured.
  __weak UIView* _referenceView;
  // Initial touch location in `_referenceView`.
  CGPoint _startPoint;
  // Initial `tableView.contentOffset` when `_trackedTouch` began.
  CGPoint _startContentOffset;
  // Index path of the row where `_trackedTouch` began.
  NSIndexPath* _trackedIndexPath;
}

- (instancetype)initWithTarget:(id)target action:(SEL)action {
  self = [super initWithTarget:target action:action];
  if (self) {
    self.cancelsTouchesInView = NO;
    self.delaysTouchesBegan = NO;
    self.delaysTouchesEnded = NO;
  }
  return self;
}

- (void)cancelPendingPrerender {
  BOOL hadPendingTouch = (_trackedTouch != nil) || _timer.IsRunning();
  [self clearTrackingState];
  if (hadPendingTouch) {
    self.state = UIGestureRecognizerStateFailed;
  }
}

#pragma mark - UIGestureRecognizerSubclass

- (BOOL)canPreventGestureRecognizer:
    (UIGestureRecognizer*)preventedGestureRecognizer {
  return NO;
}

- (void)touchesBegan:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event {
  [super touchesBegan:touches withEvent:event];

  // Multi-touch is not a single-row tap.
  if (_trackedTouch || touches.count != 1 ||
      [event touchesForGestureRecognizer:self].count > 1) {
    [self clearTrackingState];
    self.state = UIGestureRecognizerStateFailed;
    return;
  }

  UITableView* tableView = [self tableView];
  if (!CanPrerenderInTableView(tableView)) {
    self.state = UIGestureRecognizerStateFailed;
    return;
  }

  UITouch* touch = touches.anyObject;
  if (IsTouchInsideInteractiveSubview(touch, tableView)) {
    self.state = UIGestureRecognizerStateFailed;
    return;
  }

  NSIndexPath* indexPath =
      [tableView indexPathForRowAtPoint:[touch locationInView:tableView]];
  if (!indexPath) {
    self.state = UIGestureRecognizerStateFailed;
    return;
  }

  _trackedTouch = touch;
  UIView* referenceView = ReferenceViewForView(tableView);
  _referenceView = referenceView;
  _startPoint = [touch locationInView:referenceView];
  _startContentOffset = tableView.contentOffset;
  _trackedIndexPath = indexPath;

  base::TimeDelta delay = GetOmniboxPrerenderOnTouchDownDelay();
  if (delay.is_zero()) {
    [self triggerPrerender];
    return;
  }

  __weak __typeof(self) weakSelf = self;
  _timer.Start(FROM_HERE, delay, base::BindOnce(^{
                 [weakSelf triggerPrerender];
               }));
}

- (void)touchesMoved:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event {
  [super touchesMoved:touches withEvent:event];

  UITouch* trackedTouch = _trackedTouch;
  if (!trackedTouch || ![touches containsObject:trackedTouch]) {
    return;
  }

  UITableView* tableView = [self tableView];
  if (!CanPrerenderInTableView(tableView) ||
      [self hasTrackedTouchOrTableMoved:tableView]) {
    [self clearTrackingState];
    self.state = UIGestureRecognizerStateFailed;
  }
}

- (void)touchesEnded:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event {
  [super touchesEnded:touches withEvent:event];

  UITouch* trackedTouch = _trackedTouch;
  if (!trackedTouch || ![touches containsObject:trackedTouch]) {
    return;
  }

  [self clearTrackingState];
  self.state = UIGestureRecognizerStateFailed;
}

- (void)touchesCancelled:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event {
  [super touchesCancelled:touches withEvent:event];

  UITouch* trackedTouch = _trackedTouch;
  if (!trackedTouch || ![touches containsObject:trackedTouch]) {
    return;
  }

  [self clearTrackingState];
  self.state = UIGestureRecognizerStateFailed;
}

- (void)reset {
  [super reset];
  [self clearTrackingState];
}

#pragma mark - Private

/// Returns the attached `UITableView`, or `nil` if detached.
- (UITableView*)tableView {
  if (!self.view) {
    return nil;
  }
  return base::apple::ObjCCastStrict<UITableView>(self.view);
}

/// Returns YES if `_trackedTouch` moved beyond the stationary threshold,
/// `tableView.contentOffset` changed, or the reference view changed (e.g. the
/// popup was detached from its window) since `touchesBegan:withEvent:`.
- (BOOL)hasTrackedTouchOrTableMoved:(UITableView*)tableView {
  UITouch* trackedTouch = _trackedTouch;
  UIView* referenceView = _referenceView;
  if (!trackedTouch || !referenceView ||
      referenceView != ReferenceViewForView(tableView) ||
      !CGPointEqualToPoint(tableView.contentOffset, _startContentOffset)) {
    return YES;
  }
  CGPoint currentPoint = [trackedTouch locationInView:referenceView];
  CGFloat dx = currentPoint.x - _startPoint.x;
  CGFloat dy = currentPoint.y - _startPoint.y;
  return std::hypot(dx, dy) > kTouchDownMovementThreshold;
}

/// Stops any pending delay timer and clears per-touch tracking state.
- (void)clearTrackingState {
  _timer.Stop();
  _trackedTouch = nil;
  _referenceView = nil;
  _startPoint = CGPointZero;
  _startContentOffset = CGPointZero;
  _trackedIndexPath = nil;
}

/// Re-validates the table view, touch state, movement, and touched row when
/// the delay elapses, then transitions to failed and notifies
/// `prerenderDelegate`.
- (void)triggerPrerender {
  UITableView* tableView = [self tableView];
  UITouch* trackedTouch = _trackedTouch;
  if (!trackedTouch || !_trackedIndexPath ||
      !IsActiveTouchPhase(trackedTouch.phase) ||
      !CanPrerenderInTableView(tableView) ||
      [self hasTrackedTouchOrTableMoved:tableView]) {
    [self clearTrackingState];
    self.state = UIGestureRecognizerStateFailed;
    return;
  }

  NSIndexPath* currentIndexPath = [tableView
      indexPathForRowAtPoint:[trackedTouch locationInView:tableView]];
  if (![currentIndexPath isEqual:_trackedIndexPath]) {
    [self clearTrackingState];
    self.state = UIGestureRecognizerStateFailed;
    return;
  }

  NSIndexPath* indexPath = _trackedIndexPath;
  [self clearTrackingState];
  self.state = UIGestureRecognizerStateFailed;
  [self.prerenderDelegate touchDownGestureRecognizer:self
                 detectedPrerenderGestureAtIndexPath:indexPath];
}

@end
