// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_ACCOUNT_PICKER_UI_BUNDLED_ACCOUNT_PICKER_SCREEN_ACCOUNT_PICKER_SCREEN_VIEW_CONTROLLER_H_
#define IOS_CHROME_BROWSER_ACCOUNT_PICKER_UI_BUNDLED_ACCOUNT_PICKER_SCREEN_ACCOUNT_PICKER_SCREEN_VIEW_CONTROLLER_H_

#import <UIKit/UIKit.h>

#import "ios/chrome/browser/shared/ui/elements/self_sizing_form_sheet_navigation_controller.h"

// Protocol to implement for view controller pushed to
// `AccountPickerScreenNavigationController` or
// `SelfSizingFormSheetNavigationController`.
@protocol
    AccountPickerScreenViewController <SelfSizingFormSheetChildViewController>

// Returns the desired height for the view controller to fit at `width`.
// Excludes the navigation bar height and bottom safe area insets when
// `kConsistencySigninFormSheet` is enabled, and includes both when disabled.
- (CGFloat)layoutFittingHeightForWidth:(CGFloat)width;

@end

#endif  // IOS_CHROME_BROWSER_ACCOUNT_PICKER_UI_BUNDLED_ACCOUNT_PICKER_SCREEN_ACCOUNT_PICKER_SCREEN_VIEW_CONTROLLER_H_
