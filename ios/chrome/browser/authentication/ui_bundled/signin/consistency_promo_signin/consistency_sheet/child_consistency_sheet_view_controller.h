// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_AUTHENTICATION_UI_BUNDLED_SIGNIN_CONSISTENCY_PROMO_SIGNIN_CONSISTENCY_SHEET_CHILD_CONSISTENCY_SHEET_VIEW_CONTROLLER_H_
#define IOS_CHROME_BROWSER_AUTHENTICATION_UI_BUNDLED_SIGNIN_CONSISTENCY_PROMO_SIGNIN_CONSISTENCY_SHEET_CHILD_CONSISTENCY_SHEET_VIEW_CONTROLLER_H_

#import <UIKit/UIKit.h>

#import "ios/chrome/browser/shared/ui/elements/self_sizing_form_sheet_navigation_controller.h"

// Protocol to implement for view controller pushed to
// `ConsistencySheetNavigationController` or
// `SelfSizingFormSheetNavigationController`.
@protocol
    ChildConsistencySheetViewController <SelfSizingFormSheetChildViewController>

// Returns the desired height for the view controller to fit at `width`.
// Excludes the navigation bar height and bottom safe area insets when
// `kConsistencySigninFormSheet` is enabled, and includes both when disabled.
- (CGFloat)layoutFittingHeightForWidth:(CGFloat)width;

@end

#endif  // IOS_CHROME_BROWSER_AUTHENTICATION_UI_BUNDLED_SIGNIN_CONSISTENCY_PROMO_SIGNIN_CONSISTENCY_SHEET_CHILD_CONSISTENCY_SHEET_VIEW_CONTROLLER_H_
