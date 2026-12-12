// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_UI_INTELLIGENCE_UI_CONSTANTS_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_UI_INTELLIGENCE_UI_CONSTANTS_H_

#import <CoreGraphics/CoreGraphics.h>
#import <Foundation/Foundation.h>

// Standard spacing constants for intelligence UI elements.
inline constexpr CGFloat kIntelligenceSpacingTiny = 4.0;
inline constexpr CGFloat kIntelligenceSpacingSmall = 8.0;
inline constexpr CGFloat kIntelligenceSpacingMedium = 12.0;
inline constexpr CGFloat kIntelligenceSpacingLarge = 16.0;

// Width of the leading icon container in `IntelligenceHeaderView`, aligned with
// the worklog timeline gutter.
inline constexpr CGFloat kIntelligenceHeaderLeadingIconContainerWidth = 50.0;

// Accessibility identifier for the activity indicator in
// `IntelligenceHeaderView`.
inline constexpr NSString* const
    kIntelligenceHeaderActivityIndicatorAccessibilityIdentifier =
        @"IntelligenceHeaderActivityIndicatorAccessibilityIdentifier";

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_UI_INTELLIGENCE_UI_CONSTANTS_H_
