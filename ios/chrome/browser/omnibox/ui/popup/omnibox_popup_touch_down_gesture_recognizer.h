// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_OMNIBOX_UI_POPUP_OMNIBOX_POPUP_TOUCH_DOWN_GESTURE_RECOGNIZER_H_
#define IOS_CHROME_BROWSER_OMNIBOX_UI_POPUP_OMNIBOX_POPUP_TOUCH_DOWN_GESTURE_RECOGNIZER_H_

#import <UIKit/UIKit.h>

@class OmniboxPopupTouchDownGestureRecognizer;

/// Delegate notified when a stationary touch-down on a popup row should start
/// prerendering.
@protocol OmniboxPopupTouchDownGestureRecognizerDelegate <NSObject>

/// Called after the touch has remained stationary on the row at `indexPath`
/// for the configured touch-down delay.
- (void)touchDownGestureRecognizer:
            (OmniboxPopupTouchDownGestureRecognizer*)recognizer
    detectedPrerenderGestureAtIndexPath:(NSIndexPath*)indexPath;

@end

/// Passive gesture recognizer attached to the omnibox popup table view when
/// `kOmniboxPrerenderOnTouchDown` is enabled. Observes touch-down events
/// without interfering with scrolling or row selection, and triggers
/// prerendering once the finger stays stationary on a row for the configured
/// delay so scroll gestures do not start prerenders.
@interface OmniboxPopupTouchDownGestureRecognizer : UIGestureRecognizer

/// Delegate notified when prerendering should trigger.
@property(nonatomic, weak) id<OmniboxPopupTouchDownGestureRecognizerDelegate>
    prerenderDelegate;

/// Cancels any pending touch-down timer and clears touch tracking state.
- (void)cancelPendingPrerender;

@end

#endif  // IOS_CHROME_BROWSER_OMNIBOX_UI_POPUP_OMNIBOX_POPUP_TOUCH_DOWN_GESTURE_RECOGNIZER_H_
