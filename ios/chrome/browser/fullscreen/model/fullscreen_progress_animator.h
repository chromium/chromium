// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_FULLSCREEN_MODEL_FULLSCREEN_PROGRESS_ANIMATOR_H_
#define IOS_CHROME_BROWSER_FULLSCREEN_MODEL_FULLSCREEN_PROGRESS_ANIMATOR_H_

#import <UIKit/UIKit.h>

#import "base/time/time.h"

// Block invoked on each animation frame with the normalized spring fraction
// (`easedProgress` sweeps from 0.0 to 1.0, and may briefly overshoot 1.0 on
// high initial velocity before settling at 1.0).
typedef void (^FullscreenProgressUpdateHandler)(double easedProgress);

// Drives frame-by-frame interpolation of a critically damped spring curve with
// a `CADisplayLink`.
//
// This exists so that observers whose UI is a *non-linear* function of
// progress, or relies on non-animatable properties (such as `WKWebView`
// viewport insets), can be given real intermediate values. Observers whose UI
// is an affine function of progress do not need this: a UIKit animation already
// interpolates their result identically, for free, off the main thread.
//
// The interpolation curve deliberately matches the UIKit spring driving the
// rest of the fullscreen UI, so per-frame observers stay visually in lockstep
// with their UIKit-animated neighbours.
@interface FullscreenProgressAnimator : NSObject

// Whether a display link is currently scheduled.
@property(nonatomic, readonly, getter=isAnimating) BOOL animating;

// Initializes the animator. `updateHandler` is invoked on every frame,
// including a final invocation with 1.0 when the animation finishes.
- (instancetype)initWithUpdateHandler:
    (FullscreenProgressUpdateHandler)updateHandler NS_DESIGNATED_INITIALIZER;
- (instancetype)init NS_UNAVAILABLE;

// Starts evaluating the spring curve over `duration` with normalized
// `initialVelocity` (the fraction of the remaining distance covered per second
// at t = 0). Supersedes any in-flight animation. If `duration` is non-positive,
// settles synchronously by invoking `updateHandler` with 1.0 without scheduling
// a display link.
- (void)animateWithDuration:(base::TimeDelta)duration
            initialVelocity:(CGFloat)initialVelocity;

// Invalidates the display link without invoking `updateHandler`. Must be called
// before the owner is destroyed: a scheduled `CADisplayLink` retains its
// target, so `-dealloc` alone will never run.
- (void)stop;

@end

#endif  // IOS_CHROME_BROWSER_FULLSCREEN_MODEL_FULLSCREEN_PROGRESS_ANIMATOR_H_
