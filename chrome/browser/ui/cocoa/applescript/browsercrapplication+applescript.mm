// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import <Foundation/Foundation.h>

#include <optional>

#import "chrome/browser/ui/cocoa/applescript/bookmark_folder_applescript.h"
#import "chrome/browser/ui/cocoa/applescript/bookmark_node_applescript.h"
#import "chrome/browser/ui/cocoa/applescript/browsercrapplication+applescript.h"
#import "chrome/browser/ui/cocoa/applescript/constants_applescript.h"
#import "chrome/browser/ui/cocoa/applescript/profile_applescript.h"
#import "chrome/browser/ui/cocoa/applescript/window_applescript.h"
#include "components/bookmarks/browser/bookmark_model.h"

using bookmarks::BookmarkModel;

@implementation BrowserCrApplication (AppleScriptAdditions)

- (NSArray<ProfileAppleScript*>*)appleScriptProfiles {
  return ProfileAppleScript.nonGuestProfiles;
}

- (NSArray<WindowAppleScript*>*)appleScriptWindows {
  return AppleScript::GetWindowsForContainer(/*profile_path=*/std::nullopt);
}

- (void)insertInAppleScriptWindows:(WindowAppleScript*)aWindow {
  // AppleScript has already created the window object, so no work needs to be
  // done.
}

- (void)insertInAppleScriptWindows:(WindowAppleScript*)aWindow
                           atIndex:(int)index {
  // AppleScript has already created the window object, so move it to the
  // correct index. Note that while AppleScript is 1-based, this call is
  // scripting KVC, so that offset has already been handled and the index passed
  // in is 0-based.
  AppleScript::InsertWindowInContainerAtIndex(aWindow, index,
                                              /*profile_path=*/std::nullopt);
}

- (void)removeFromAppleScriptWindowsAtIndex:(int)index {
  // Invoked by `NSDeleteCommand` (e.g. `delete window 1`). Note that while
  // AppleScript is 1-based, this call is scripting KVC, so that offset has
  // already been handled and the index passed in is 0-based.
  AppleScript::RemoveWindowFromContainerAtIndex(index,
                                                /*profile_path=*/std::nullopt);
}

- (NSScriptObjectSpecifier*)objectSpecifier {
  return nil;
}

- (BookmarkFolderAppleScript*)otherBookmarks {
  BookmarkModel* model = AppleScript::GetLoadedBookmarkModel();
  if (!model) {
    return nil;
  }

  BookmarkFolderAppleScript* otherBookmarks = [[BookmarkFolderAppleScript alloc]
      initWithBookmarkNode:model->other_node()];
  [otherBookmarks setContainer:self
                      property:AppleScript::kBookmarkFoldersProperty];
  return otherBookmarks;
}

- (BookmarkFolderAppleScript*)bookmarksBar {
  BookmarkModel* model = AppleScript::GetLoadedBookmarkModel();
  if (!model) {
    return nil;
  }

  BookmarkFolderAppleScript* bookmarksBar = [[BookmarkFolderAppleScript alloc]
      initWithBookmarkNode:model->bookmark_bar_node()];
  [bookmarksBar setContainer:self
                    property:AppleScript::kBookmarkFoldersProperty];
  return bookmarksBar;
}

- (NSArray<BookmarkFolderAppleScript*>*)bookmarkFolders {
  NSMutableArray<BookmarkFolderAppleScript*>* folders =
      [NSMutableArray arrayWithCapacity:2];
  if (BookmarkFolderAppleScript* otherBookmarks = self.otherBookmarks) {
    [folders addObject:otherBookmarks];
  }
  if (BookmarkFolderAppleScript* bookmarksBar = self.bookmarksBar) {
    [folders addObject:bookmarksBar];
  }
  return folders;
}

@end
