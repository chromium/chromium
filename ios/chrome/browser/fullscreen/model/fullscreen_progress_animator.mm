// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/fullscreen/model/fullscreen_progress_animator.h"

#import <QuartzCore/QuartzCore.h>

#import <algorithm>
#import <cmath>

#import "base/check.h"

namespace {

// Empirically derived factor relating a UIKit spring's nominal duration to its
// angular frequency. UIKit treats the duration as the point at which the
// spring has visually settled rather than as a hard stop, so this converts
// between the two conventions.
constexpr double kSpringSettlingFactor = 9.233414;

// Evaluates the unit step response of a critically damped spring at `elapsed`
// seconds, matching UIKit's `usingSpringWithDamping:1.0` curve.
double CriticallyDampedSpringProgress(double elapsed,
                                      double duration,
                                      double initial_velocity) {
  if (duration <= 0.0 || elapsed >= duration) {
    return 1.0;
  }
  if (elapsed <= 0.0) {
    return 0.0;
  }

  // Unit step response of a critically damped second order system:
  //   x(t) = 1 - (1 + (w - v0) * t) * e^(-w * t)
  const double omega = kSpringSettlingFactor / duration;
  return 1.0 - (1.0 + (omega - initial_velocity) * elapsed) *
                   std::exp(-omega * elapsed);
}

}  // namespace

@implementation FullscreenProgressAnimator {
  FullscreenProgressUpdateHandler _updateHandler;

  CADisplayLink* _displayLink;
  CFTimeInterval _animationStartTime;

  CGFloat _initialVelocity;
  base::TimeDelta _duration;
}

- (instancetype)initWithUpdateHandler:
    (FullscreenProgressUpdateHandler)updateHandler {
  self = [super init];
  if (self) {
    CHECK(updateHandler);
    _updateHandler = [updateHandler copy];
  }
  return self;
}

- (void)dealloc {
  // Only reachable once the display link has been invalidated, since a
  // scheduled link retains its target. Owners must call `-stop` explicitly.
  [self invalidateDisplayLink];
}

#pragma mark - Public

- (void)animateWithDuration:(base::TimeDelta)duration
            initialVelocity:(CGFloat)initialVelocity {
  _initialVelocity = initialVelocity;
  _duration = duration;

  if (!duration.is_positive()) {
    [self finish];
    return;
  }

  // Anchor to the commit clock rather than the first display-link tick so
  // frame 1 advances in lockstep with concurrent UIKit spring animations.
  _animationStartTime = CACurrentMediaTime();

  if (!_displayLink) {
    _displayLink =
        [CADisplayLink displayLinkWithTarget:self
                                    selector:@selector(handleDisplayLink:)];
    [_displayLink addToRunLoop:[NSRunLoop mainRunLoop]
                       forMode:NSRunLoopCommonModes];
  }
  _animating = YES;
}

- (void)stop {
  [self invalidateDisplayLink];
  _animating = NO;
}

#pragma mark - Private

// Tears down the display link, releasing its strong reference to `self`.
- (void)invalidateDisplayLink {
  [_displayLink invalidate];
  _displayLink = nil;
  _animationStartTime = 0;
}

// Handles a single frame tick: evaluates the spring curve and reports it.
- (void)handleDisplayLink:(CADisplayLink*)displayLink {
  // Target the frame currently being composed rather than the one just shown,
  // so the value reported is the one that will actually be displayed.
  CFTimeInterval frameTime = displayLink.targetTimestamp > 0
                                 ? displayLink.targetTimestamp
                                 : displayLink.timestamp;
  CFTimeInterval elapsed = std::max(0.0, frameTime - _animationStartTime);

  if (elapsed >= _duration.InSecondsF()) {
    [self finish];
    return;
  }

  const double easedProgress = CriticallyDampedSpringProgress(
      elapsed, _duration.InSecondsF(), _initialVelocity);
  _updateHandler(easedProgress);
}

// Settles exactly at 1.0 and notifies the owner.
- (void)finish {
  // Retain `_updateHandler` locally before invalidating the display link (which
  // may drop the last strong reference to `self`) and clear `_animating` before
  // invoking the callback so reentrant callers observe settled state.
  FullscreenProgressUpdateHandler updateHandler = _updateHandler;
  [self invalidateDisplayLink];
  _animating = NO;
  updateHandler(1.0);
}

@end
