// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_TAB_SWITCHER_UI_BUNDLED_TAB_GRID_GRID_TAB_ACTUATION_OVERLAY_VIEW_H_
#define IOS_CHROME_BROWSER_TAB_SWITCHER_UI_BUNDLED_TAB_GRID_GRID_TAB_ACTUATION_OVERLAY_VIEW_H_

#import <UIKit/UIKit.h>

// Container view displaying the actor actuation scrim and inner glow on a Tab
// Grid cell.
@interface TabActuationOverlayView : UIView

// Corner radius applied to the overlay mask and inner glow perimeter. Defaults
// to `kGridCellCornerRadius`.
@property(nonatomic, assign) CGFloat cornerRadius;

@end

#endif  // IOS_CHROME_BROWSER_TAB_SWITCHER_UI_BUNDLED_TAB_GRID_GRID_TAB_ACTUATION_OVERLAY_VIEW_H_
