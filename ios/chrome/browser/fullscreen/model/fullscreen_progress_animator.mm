// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/fullscreen/model/fullscreen_progress_animator.h"

#import <QuartzCore/QuartzCore.h>

#import <algorithm>

#import "base/check.h"
#import "ios/web/common/critically_damped_spring.h"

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

  const double easedProgress = web::CriticallyDampedSpringProgress(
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
