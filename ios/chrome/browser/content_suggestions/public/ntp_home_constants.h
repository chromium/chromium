// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_CONTENT_SUGGESTIONS_PUBLIC_NTP_HOME_CONSTANTS_H_
#define IOS_CHROME_BROWSER_CONTENT_SUGGESTIONS_PUBLIC_NTP_HOME_CONSTANTS_H_

#import <UIKit/UIKit.h>

namespace ntp_home {

// Returns the accessibility identifier used by the fake omnibox.
NSString* FakeOmniboxAccessibilityID();

// Returns the accessibility identifier used by the Discover header title.
NSString* DiscoverHeaderTitleAccessibilityID();

// Returns the accessibility identifier used by the NTP logo.
NSString* NTPLogoAccessibilityID();

// Dimension of user's identity avatar as a square image.
extern const CGFloat kIdentityAvatarDiameter;
// Margin around identity avatar and customization menu.
extern const CGFloat kHeaderIconMargin;
// Padding around user's identity avatar and its margin.
extern const CGFloat kIdentityAvatarPadding;
// Dimension of signed-out identity icon.
extern const CGFloat kSignedOutIdentityIconSize;
// Dimension of a menu button's icon.
extern const CGFloat kNTPMenuButtonIconSize;
// Dimension of a menu button.
extern const CGFloat kNTPMenuButtonDimension;
// The corner radius of a menu button.
extern const CGFloat kNTPMenuButtonCornerRadius;
// The alpha of an unthemed menu button in light mode.
extern const CGFloat kNTPMenuButtonLightUnthemedAlpha;

// The background color of the NTP.
UIColor* NTPBackgroundColor();

}  // namespace ntp_home

#endif  // IOS_CHROME_BROWSER_CONTENT_SUGGESTIONS_PUBLIC_NTP_HOME_CONSTANTS_H_
