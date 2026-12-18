// Copyright 2010 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_COCOA_APPLESCRIPT_BOOKMARK_FOLDER_APPLESCRIPT_H_
#define CHROME_BROWSER_UI_COCOA_APPLESCRIPT_BOOKMARK_FOLDER_APPLESCRIPT_H_

#import <Foundation/Foundation.h>

#include <cstddef>

#import "chrome/browser/ui/cocoa/applescript/bookmark_node_applescript.h"

@class BookmarkItemAppleScript;

// Represent a bookmark folder scriptable object in AppleScript.
@interface BookmarkFolderAppleScript : BookmarkNodeAppleScript

// Returns an array of all the bookmark folders contained within this particular
// folder.
@property(readonly) NSArray<BookmarkFolderAppleScript*>* bookmarkFolders;

// Returns an array of all the bookmark items contained within this particular
// folder.
@property(readonly) NSArray<BookmarkItemAppleScript*>* bookmarkItems;

// Bookmark folder manipulation methods.

// Insert a `BookmarkFolderAppleScript` at the end of the `bookmarkFolders`
// array.
- (void)insertInBookmarkFolders:(BookmarkFolderAppleScript*)aBookmarkFolder;

// Insert a `BookmarkFolderAppleScript` at a given index in the
// `bookmarkFolders` array.
//
// Called by AppleScript which takes care of bounds checking; all other callers
// must do so themselves.
- (void)insertInBookmarkFolders:(BookmarkFolderAppleScript*)aBookmarkFolder
                        atIndex:(size_t)index;

// Remove a `BookmarkFolderAppleScript` from the `bookmarkFolders` array at a
// given index.
//
// Called by AppleScript which takes care of bounds checking; all other callers
// must do so themselves.
- (void)removeFromBookmarkFoldersAtIndex:(size_t)index;

// Bookmark item manipulation methods.

// Insert a `BookmarkItemAppleScript` at the end of the `bookmarkItems` array.
- (void)insertInBookmarkItems:(BookmarkItemAppleScript*)aBookmarkItem;

// Insert a `BookmarkItemAppleScript` at a given index in the
// `bookmarkItems` array.
//
// Called by AppleScript which takes care of bounds checking; all other callers
// must do so themselves.
- (void)insertInBookmarkItems:(BookmarkItemAppleScript*)aBookmarkItem
                      atIndex:(size_t)index;

// Remove a `BookmarkItemAppleScript` from the `bookmarkItems` array at a
// given index.
//
// Called by AppleScript which takes care of bounds checking; all other callers
// must do so themselves.
- (void)removeFromBookmarkItemsAtIndex:(size_t)index;

@end

#endif  // CHROME_BROWSER_UI_COCOA_APPLESCRIPT_BOOKMARK_FOLDER_APPLESCRIPT_H_
