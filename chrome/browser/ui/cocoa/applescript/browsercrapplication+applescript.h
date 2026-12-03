// Copyright 2010 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_COCOA_APPLESCRIPT_BROWSERCRAPPLICATION_APPLESCRIPT_H_
#define CHROME_BROWSER_UI_COCOA_APPLESCRIPT_BROWSERCRAPPLICATION_APPLESCRIPT_H_

#import <Foundation/Foundation.h>

#import "chrome/browser/chrome_browser_application_mac.h"

@class BookmarkFolderAppleScript;
@class ProfileAppleScript;
@class WindowAppleScript;

// Represent the top level application scripting object in AppleScript.
@interface BrowserCrApplication (AppleScriptAdditions)

// ----- General -----

// Always returns nil to indicate that it is the root container object.
@property(readonly) NSScriptObjectSpecifier* objectSpecifier;

// ----- Profiles -----

// Returns an array of `ProfileAppleScript*` of all user profiles in the
// application.
@property(readonly) NSArray<ProfileAppleScript*>* appleScriptProfiles;

// ----- Windows -----

// Returns an array of `WindowAppleScript`s of all the windows contained within
// the application.
@property(readonly) NSArray<WindowAppleScript*>* appleScriptWindows;

// Insert a `WindowAppleScript` at the end of the `appleScriptWindows` array.
- (void)insertInAppleScriptWindows:(WindowAppleScript*)aWindow;

// Insert a `WindowAppleScript` at a given index in the `appleScriptWindows`
// array.
//
// Called by AppleScript which takes care of bounds checking; all other callers
// must do so themselves.
- (void)insertInAppleScriptWindows:(WindowAppleScript*)aWindow
                           atIndex:(int)index;

// Remove a `WindowAppleScript` from the `appleScriptWindows` array at a given
// index.
//
// Called by AppleScript which takes care of bounds checking; all other callers
// must do so themselves.
- (void)removeFromAppleScriptWindowsAtIndex:(int)index;

// ----- Bookmarks -----

// Returns the other bookmarks bookmark folder. Returns nil on error.
@property(readonly) BookmarkFolderAppleScript* otherBookmarks;

// Returns the bookmarks bar bookmark folder. Returns nil on error.
@property(readonly) BookmarkFolderAppleScript* bookmarksBar;

// Returns the Bookmarks Bar and Other Bookmarks Folders.
@property(readonly) NSArray<BookmarkFolderAppleScript*>* bookmarkFolders;

@end

#endif  // CHROME_BROWSER_UI_COCOA_APPLESCRIPT_BROWSERCRAPPLICATION_APPLESCRIPT_H_
