// Copyright 2010 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_COCOA_APPLESCRIPT_CONSTANTS_APPLESCRIPT_H_
#define CHROME_BROWSER_UI_COCOA_APPLESCRIPT_CONSTANTS_APPLESCRIPT_H_

#import <Foundation/Foundation.h>
#include <MacTypes.h>

// The constants that are used to designate the properties of AppleScript
// scriptable items.
namespace AppleScript {

// Property to access windows.
extern NSString* const kWindowsProperty;

// Property to access profiles.
extern NSString* const kProfilesProperty;

// Property to access tabs.
extern NSString* const kTabsProperty;

// Property to access a window's active tab.
extern NSString* const kActiveTabProperty;

// Property to access a window's mode.
extern NSString* const kModeProperty;

// Property to access a window's profile.
extern NSString* const kProfileProperty;

// Property to access a tab's or bookmark item's URL.
extern NSString* const kURLProperty;

// Property to access a tab's muted state.
extern NSString* const kMutedProperty;

// Property to access a tab's pinned state.
extern NSString* const kPinnedProperty;

// Property to access bookmarks folders.
extern NSString* const kBookmarkFoldersProperty;

// Property to access bookmark items.
extern NSString* const kBookmarkItemsProperty;

// To indicate a window in normal mode.
extern NSString* const kNormalWindowMode;

// To indicate a window in incognito mode.
extern NSString* const kIncognitoWindowMode;

// Apple Event class code for a tab.
inline constexpr FourCharCode kTabClassCode = 'CrTb';

// Command argument key for `with properties` records (`make`).
extern NSString* const kKeyDictionaryArgument;

// Command argument key for `at` insertion locations (`make`).
extern NSString* const kLocationArgument;

// Command argument key for `new` / `each` object classes (`make`, `count`).
extern NSString* const kObjectClassArgument;

// Command argument key for `to` insertion locations (`move`, `duplicate`).
extern NSString* const kToLocationArgument;

// Command argument key for `with properties` records (`duplicate`).
extern NSString* const kWithPropertiesArgument;

}  // namespace AppleScript

#endif  // CHROME_BROWSER_UI_COCOA_APPLESCRIPT_CONSTANTS_APPLESCRIPT_H_
