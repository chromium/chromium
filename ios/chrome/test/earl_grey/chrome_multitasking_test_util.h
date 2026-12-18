// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_TEST_EARL_GREY_CHROME_MULTITASKING_TEST_UTIL_H_
#define IOS_CHROME_TEST_EARL_GREY_CHROME_MULTITASKING_TEST_UTIL_H_

#import <Foundation/Foundation.h>

// Specifies which side of the screen a window is positioned on when arranging
// multi-window layouts via `ChromeMultitaskingTestUtil`.
enum class ChromeMultitaskingWindowSide {
  // Positions the window in the upper-left half of the screen.
  kLeft,
  // Positions the window in the upper-right half of the screen.
  kRight,
};

// Reusable utility class containing gestures and checks to manipulate
// iPad multitasking windows and Stage Manager / Windowed Apps mode.
// Designed for iPad running iOS 26+, which relies on free-floating window
// corner-resize and title-bar gestures (earlier iPadOS versions tile windows
// side-by-side automatically in Split View and do not have these handles).
API_AVAILABLE(ios(26.0))
@interface ChromeMultitaskingTestUtil : NSObject

// Drags the bottom-right corner of the window inwards to put the app in
// windowed mode (Stage Manager). Asserts that the window successfully enters
// windowed mode.
+ (void)moveToWindowedMode;

// Drags the bottom-left corner of the window to transition the app to compact
// width. Asserts that the window successfully transitions to compact width.
+ (void)resizeWindowToCompact;

// Drags the bottom-left corner of the window back towards the left edge to
// restore regular width size class. Asserts that the window successfully
// transitions to regular width.
+ (void)resizeWindowToRegular;

// Restores window 0 to fullscreen mode from any windowed position. When calling
// after moving the window away from the top-left corner, ensure the top title
// bar is unobstructed (such as on the New Tab Page). Asserts that the window
// successfully exits windowed mode.
+ (void)moveToFullscreenMode;

// Ensures the window identified by 0-based `windowNumber` is in compact width
// and positions it in the upper-left or upper-right half of the screen (`side`)
// so two windows can sit side-by-side without overlapping and above the
// software keyboard. For window 0, enters windowed mode first if currently
// fullscreen. Requires portrait orientation and an unobstructed top title bar
// (such as on the New Tab Page). Asserts that the window reaches the target
// side and its frame stabilizes.
+ (void)positionWindowWithNumber:(int)windowNumber
                          onSide:(ChromeMultitaskingWindowSide)side;

@end

#endif  // IOS_CHROME_TEST_EARL_GREY_CHROME_MULTITASKING_TEST_UTIL_H_
