// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_SHARED_UI_ELEMENTS_SELF_SIZING_FORM_SHEET_NAVIGATION_CONTROLLER_H_
#define IOS_CHROME_BROWSER_SHARED_UI_ELEMENTS_SELF_SIZING_FORM_SHEET_NAVIGATION_CONTROLLER_H_

#import <UIKit/UIKit.h>

// Protocol implemented by view controllers hosted inside a
// `SelfSizingFormSheetNavigationController`.
@protocol SelfSizingFormSheetChildViewController <NSObject>

// Returns the desired content height for the view controller to fit at `width`,
// excluding the navigation bar height and bottom safe area insets.
- (CGFloat)layoutFittingHeightForWidth:(CGFloat)width;

@end

// Navigation controller presented as a `UIModalPresentationFormSheet` that
// sizes itself to fit the current top child view controller.
//
// In compact size classes (iPhone / iPad Split View), it configures a custom
// content-fitting `UISheetPresentationControllerDetent`. In regular size
// classes (full-screen iPad), it sets `preferredContentSize` to a fixed width
// and caps height relative to the presenting window.
//
// Child view controllers must conform to
// `SelfSizingFormSheetChildViewController`.
@interface SelfSizingFormSheetNavigationController : UINavigationController

// Updates sheet sizing for an upcoming navigation transition and restores
// sizing if an interactive pop is cancelled. Callers acting as the
// `UINavigationControllerDelegate` should invoke this from
// `-navigationController:willShowViewController:animated:`.
- (void)willShowViewControllerAnimated:(BOOL)animated;

@end

#endif  // IOS_CHROME_BROWSER_SHARED_UI_ELEMENTS_SELF_SIZING_FORM_SHEET_NAVIGATION_CONTROLLER_H_
