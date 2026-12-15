// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import <QuartzCore/QuartzCore.h>
#import <UIKit/UIKit.h>
#import <objc/runtime.h>

namespace {

// Visual style modeled after iOS Simulator's "Show Single Touches": a
// translucent dark center with a light ring and dark halo so it stays visible
// on both light and dark backgrounds.
constexpr CGFloat kTouchIndicatorDiameter = 44.0;
constexpr CGFloat kTouchIndicatorBorderWidth = 2.0;
constexpr CGFloat kTouchIndicatorShadowRadius = 3.0;
constexpr float kTouchIndicatorShadowOpacity = 0.55f;
constexpr CGFloat kTouchIndicatorZPosition = 10000.0;
// Keeps quick (~8 ms) synthetic taps visible across multiple frames of 30 fps
// screencasts after release.
constexpr double kTouchHoldDurationSeconds = 0.3;

// Returns the map of active touches (keyed by pointer identity) to their
// on-screen indicator layers.
NSMapTable<UITouch*, CALayer*>* ActiveLayers() {
  static NSMapTable<UITouch*, CALayer*>* active_layers = nil;
  static dispatch_once_t once_token;
  dispatch_once(&once_token, ^{
    active_layers = [NSMapTable
        mapTableWithKeyOptions:NSPointerFunctionsStrongMemory |
                               NSPointerFunctionsObjectPointerPersonality
                  valueOptions:NSPointerFunctionsStrongMemory];
  });
  return active_layers;
}

// Returns a private serial GCD queue for scheduling delayed indicator removal.
// EarlGrey's synchronization tracks `dispatch_after` calls on the main queue
// and `NSTimer`s on the main run loop, so scheduling the hold timer there would
// stall every test interaction for `kTouchHoldDurationSeconds`. Using a private
// GCD queue keeps the delay untracked by EarlGrey and avoids depending on
// `//base` task runners from a `+load` swizzle shared across EarlGrey host
// apps.
dispatch_queue_t RemovalQueue() {
  static dispatch_queue_t queue = nil;
  static dispatch_once_t once_token;
  dispatch_once(&once_token, ^{
    queue = dispatch_queue_create("org.chromium.eg_show_touches",
                                  DISPATCH_QUEUE_SERIAL);
  });
  return queue;
}

// Runs `block` without Core Animation implicit transitions so EarlGrey never
// observes untracked animations from indicator updates.
void PerformWithoutImplicitActions(void (^block)(void)) {
  [CATransaction begin];
  [CATransaction setDisableActions:YES];
  block();
  [CATransaction commit];
}

// Removes `layer` from its superlayer with implicit Core Animation transitions
// disabled. Must be called on the main thread.
void RemoveIndicatorLayer(CALayer* layer) {
  if (!layer) {
    return;
  }
  PerformWithoutImplicitActions(^{
    [layer removeFromSuperlayer];
  });
}

// Creates a plain circular CALayer (not a UIView or CAShapeLayer) so
// hit-testing, accessibility, window enumeration, and EarlGrey's quick
// visibility checker ignore it.
CALayer* CreateIndicatorLayer(CGPoint location) {
  CALayer* layer = [CALayer layer];
  layer.bounds =
      CGRectMake(0, 0, kTouchIndicatorDiameter, kTouchIndicatorDiameter);
  layer.position = location;
  layer.cornerRadius = kTouchIndicatorDiameter / 2.0;
  layer.backgroundColor = [UIColor colorWithWhite:0.0 alpha:0.32].CGColor;
  layer.borderColor = [UIColor colorWithWhite:1.0 alpha:0.9].CGColor;
  layer.borderWidth = kTouchIndicatorBorderWidth;
  layer.shadowColor = UIColor.blackColor.CGColor;
  layer.shadowOffset = CGSizeZero;
  layer.shadowRadius = kTouchIndicatorShadowRadius;
  layer.shadowOpacity = kTouchIndicatorShadowOpacity;
  layer.shadowPath =
      [UIBezierPath bezierPathWithOvalInRect:layer.bounds].CGPath;
  layer.zPosition = kTouchIndicatorZPosition;
  return layer;
}

// Updates on-screen touch indicator layers for all touches in `event`.
void HandleTouchEvent(UIEvent* event) {
  if (event.type != UIEventTypeTouches) {
    return;
  }

  NSMapTable<UITouch*, CALayer*>* active_layers = ActiveLayers();
  for (UITouch* touch in event.allTouches) {
    UIWindow* window = touch.window;
    if (!window) {
      continue;
    }
    CALayer* layer = [active_layers objectForKey:touch];
    switch (touch.phase) {
      case UITouchPhaseBegan: {
        // Replace any existing layer if the same live `UITouch` begins again.
        // (`active_layers` strongly retains keys, so a hit cannot be a reused
        // address from a deallocated `UITouch`.)
        CALayer* new_layer =
            CreateIndicatorLayer([touch locationInView:window]);
        PerformWithoutImplicitActions(^{
          [layer removeFromSuperlayer];
          [window.layer addSublayer:new_layer];
        });
        [active_layers setObject:new_layer forKey:touch];
        break;
      }

      case UITouchPhaseMoved:
      case UITouchPhaseStationary: {
        if (!layer) {
          break;
        }
        CGPoint location = [touch locationInView:window];
        PerformWithoutImplicitActions(^{
          layer.position = location;
        });
        break;
      }

      case UITouchPhaseEnded:
      case UITouchPhaseCancelled: {
        if (!layer) {
          break;
        }
        [active_layers removeObjectForKey:touch];
        if (layer.superlayer == window.layer) {
          CGPoint location = [touch locationInView:window];
          PerformWithoutImplicitActions(^{
            layer.position = location;
          });
        }
        // Build the removal block on the main thread so `weak_layer` is never
        // copied or retained/released on `RemovalQueue()`.
        __weak CALayer* weak_layer = layer;
        dispatch_block_t remove_block = ^{
          RemoveIndicatorLayer(weak_layer);
        };
        dispatch_after(
            dispatch_time(
                DISPATCH_TIME_NOW,
                static_cast<int64_t>(kTouchHoldDurationSeconds * NSEC_PER_SEC)),
            RemovalQueue(), ^{
              dispatch_async(dispatch_get_main_queue(), remove_block);
            });
        break;
      }

      case UITouchPhaseRegionEntered:
      case UITouchPhaseRegionMoved:
      case UITouchPhaseRegionExited:
        // Indirect/hover pointer region phases are intentionally ignored.
        break;
    }
  }

  // Prune any active touch whose window was torn down or whose end/cancel event
  // was skipped (for example, if a window dismisses or a gesture aborts
  // mid-touch). Remove these immediately since they are only discovered on a
  // subsequent touch event.
  NSMutableArray<UITouch*>* stale_touches = nil;
  for (UITouch* touch in active_layers) {
    UITouchPhase phase = touch.phase;
    if (!touch.window || phase == UITouchPhaseEnded ||
        phase == UITouchPhaseCancelled) {
      if (!stale_touches) {
        stale_touches = [NSMutableArray array];
      }
      [stale_touches addObject:touch];
    }
  }
  for (UITouch* touch in stale_touches) {
    CALayer* layer = [active_layers objectForKey:touch];
    [active_layers removeObjectForKey:touch];
    RemoveIndicatorLayer(layer);
  }
}

}  // namespace

// Swizzles `-[UIApplication sendEvent:]` in EarlGrey app hosts to render
// transient touch indicators for synthetic and interactive touches.
@interface UIApplication (EGShowTouches)
@end

@implementation UIApplication (EGShowTouches)

+ (void)load {
  static dispatch_once_t onceToken;
  dispatch_once(&onceToken, ^{
    Class cls = [UIApplication class];
    Method originalMethod = class_getInstanceMethod(cls, @selector(sendEvent:));
    Method swizzledMethod =
        class_getInstanceMethod(cls, @selector(egShowTouches_sendEvent:));
    if (originalMethod && swizzledMethod) {
      method_exchangeImplementations(originalMethod, swizzledMethod);
    }
  });
}

- (void)egShowTouches_sendEvent:(UIEvent*)event {
  HandleTouchEvent(event);
  [self egShowTouches_sendEvent:event];
}

@end
