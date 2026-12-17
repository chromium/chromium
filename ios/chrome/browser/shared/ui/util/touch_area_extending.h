// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_SHARED_UI_UTIL_TOUCH_AREA_EXTENDING_H_
#define IOS_CHROME_BROWSER_SHARED_UI_UTIL_TOUCH_AREA_EXTENDING_H_

#import <UIKit/UIKit.h>

// A view that forwards the touches in an area larger than a subview's bounds to
// that subview, e.g. through its `-hitTest:withEvent:`. Lets callers checking
// whether a touch lands on a view, such as gesture recognizers, take that
// larger area into account.
@protocol TouchAreaExtending <NSObject>

// Returns whether the view forwards a touch at `point`, in the view's
// coordinates, to its direct `subview`.
- (BOOL)forwardsTouchAtPoint:(CGPoint)point toSubview:(UIView*)subview;

@end

#endif  // IOS_CHROME_BROWSER_SHARED_UI_UTIL_TOUCH_AREA_EXTENDING_H_
