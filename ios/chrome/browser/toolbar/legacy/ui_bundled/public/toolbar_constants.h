// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_TOOLBAR_LEGACY_UI_BUNDLED_PUBLIC_TOOLBAR_CONSTANTS_H_
#define IOS_CHROME_BROWSER_TOOLBAR_LEGACY_UI_BUNDLED_PUBLIC_TOOLBAR_CONSTANTS_H_

#import <CoreGraphics/CoreGraphics.h>
#import <Foundation/Foundation.h>

// Progress Bar Height.
extern const CGFloat kProgressBarHeight;

// Separator.
// Height of the separator. Should be aligned to upper pixel.
extern const CGFloat kToolbarSeparatorHeight;

// Toolbar Buttons.
extern const CGFloat kCancelButtonHorizontalInset;

// Top adaptive Location bar constants.
extern const CGFloat kAdaptiveLocationBarVerticalMargin;

// Additional margin, which should grow only when the preferred content size is
// non-default.
extern const CGFloat kLocationBarVerticalMarginDynamicType;

// Top margin of the top toolbar when the adaptive toolbar is unsplit.
extern const CGFloat kTopToolbarUnsplitMargin;
// Height of the omnibox in the toolbar. Used for both toolbars.
extern const CGFloat kToolbarOmniboxHeight;
// Height of the primary toolbar with omnibox with default font size.
extern const CGFloat kPrimaryToolbarWithOmniboxHeight;
// Height of the secondary toolbar without the omnibox with default font size.
extern const CGFloat kSecondaryToolbarWithoutOmniboxHeight;
// Height of the part of the toolbar not scaling up when the user changes the
// preferred font size.
extern const CGFloat kNonDynamicToolbarHeight;
// Height of the toolbar when in fullscreen.
extern const CGFloat kLegacyToolbarHeightFullscreen;
// Height of the part of the toolbar not scaling up when the user changes the
// preferred font size.
extern const CGFloat kNonDynamicToolbarHeightFullscreen;

// Accessibility identifier of the tools menu button.
extern NSString* const kLegacyToolbarToolsMenuButtonIdentifier;

// Font size for the TabGrid button containing the tab count.
extern const NSInteger kTabGridButtonFontSize;

#endif  // IOS_CHROME_BROWSER_TOOLBAR_LEGACY_UI_BUNDLED_PUBLIC_TOOLBAR_CONSTANTS_H_
