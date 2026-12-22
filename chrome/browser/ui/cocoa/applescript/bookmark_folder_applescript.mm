// Copyright 2011 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "chrome/browser/ui/cocoa/applescript/bookmark_folder_applescript.h"

#import <Foundation/Foundation.h>

#include <cstddef>
#include <optional>
#include <string>

#include "base/location.h"
#include "base/strings/sys_string_conversions.h"
#import "chrome/browser/app_controller_mac.h"
#import "chrome/browser/ui/cocoa/applescript/apple_event_util.h"
#import "chrome/browser/ui/cocoa/applescript/bookmark_item_applescript.h"
#import "chrome/browser/ui/cocoa/applescript/constants_applescript.h"
#include "chrome/browser/ui/cocoa/applescript/error_applescript.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/bookmarks/browser/bookmark_node.h"
#include "components/bookmarks/common/bookmark_metrics.h"
#include "url/gurl.h"

using bookmarks::BookmarkModel;
using bookmarks::BookmarkNode;

namespace {

enum class ChildKind {
  kFolder,
  kItem,
};

// Translates a 0-based `index` within the filtered child list of `folder` (only
// folders or only URL items, per `kind`) into a position in
// `folder.children()`.
//
// `allow_end` distinguishes insertion from removal: inserting at the end of a
// filtered list (e.g., `at after bookmark folder N`, where `index` equals the
// number of existing matching children) is valid and maps to
// `folder.children().size()`, whereas removal requires an existing child at
// `index < count`, so `allow_end` should be false.
//
// Returns std::nullopt if `index` is out of bounds.
std::optional<size_t> BookmarkManagerPositionOfChildAt(
    const BookmarkNode& folder,
    size_t index,
    ChildKind kind,
    bool allow_end) {
  const bookmarks::BookmarkNodeChildrenView children = folder.children();
  size_t match_count = 0;
  for (size_t pos = 0; pos < children.size(); ++pos) {
    const BookmarkNode* child = children[pos];
    const bool matches =
        kind == ChildKind::kFolder ? child->is_folder() : child->is_url();
    if (matches) {
      if (match_count == index) {
        return pos;
      }
      ++match_count;
    }
  }
  if (allow_end && match_count == index) {
    return children.size();
  }
  return std::nullopt;
}

}  // namespace

// /!\ Warning
//
// The design of the AppleScript dictionary with regards to bookmarks is
// deficient. The ideal design would mirror the design of the actual bookmark
// system, where a bookmark element could be either a folder or an item, and
// bookmark folders could hold any number of them, in any order.
//
// However, that's not the design that is implemented. The current design is
// that bookmark folders and bookmark items are separate and unrelated things,
// and that bookmark folders have a list of bookmark folders they contain, as
// well as a list of bookmark items they contain.
//
// That is, there are _two separate lists_.
//
// Translating from the real bookmarks system, where the children of a folder
// are a list of intermingled folders and items, is easy: walk the list of
// children, and filter out the wrong kind. (See `-bookmarkFolders` and
// `-bookmarkItems`.)
//
// Translating _to_ the real bookmarks system cannot be done in the general
// case. There is no control over the mingling of folders and items, and there
// is only vague control over the ordering of items that share a type.
//
// All this is to explain the difference in terminology between "index" and
// "bookmark manager position". An "index" value is relative to the two separate
// child lists that exist from the AppleScript perspective. The "bookmark
// manager position" is relative to the true list of (both types of) children of
// a folder in the bookmarks system.
//
// Because AppleScript maintains no state, no translation ever needs to be done
// from positions to indexes. AppleScript keeps object identifiers, and if it
// ever needs to update the index, it will re-request the list and find the item
// again by matching its ID.
//
// However, when a script requests a folder or bookmark to be moved around or
// inserted, AppleScript will request a change in index. That index will need to
// be converted into a position in the real list of children of a folder, and
// that's what `BookmarkManagerPositionOfChildAt()` is for.

@interface BookmarkFolderAppleScript ()

// Does the actual insertion of a bookmark folder at an absolute position.
- (void)insertFolder:(BookmarkFolderAppleScript*)bookmarkFolder
    atBookmarkManagerPosition:(size_t)position;

// Does the actual insertion of a bookmark item at an absolute position.
- (void)insertItem:(BookmarkItemAppleScript*)bookmarkItem
    atBookmarkManagerPosition:(size_t)position;

// Removes the bookmark child of `kind` at 0-based `index` in the filtered child
// list.
- (void)removeChildAtIndex:(size_t)index kind:(ChildKind)kind;

@end

@implementation BookmarkFolderAppleScript

- (NSArray<BookmarkFolderAppleScript*>*)bookmarkFolders {
  const BookmarkNode* folderNode = self.bookmarkNode;
  if (!folderNode) {
    return @[];
  }

  NSMutableArray<BookmarkFolderAppleScript*>* bookmarkFolders =
      [NSMutableArray arrayWithCapacity:folderNode->children().size()];

  for (const BookmarkNode* node : folderNode->children()) {
    if (!node->is_folder()) {
      continue;
    }

    BookmarkFolderAppleScript* bookmarkFolder =
        [[BookmarkFolderAppleScript alloc] initWithBookmarkNode:node];
    [bookmarkFolder setContainer:self
                        property:AppleScript::kBookmarkFoldersProperty];
    [bookmarkFolders addObject:bookmarkFolder];
  }

  return bookmarkFolders;
}

- (NSArray<BookmarkItemAppleScript*>*)bookmarkItems {
  const BookmarkNode* folderNode = self.bookmarkNode;
  if (!folderNode) {
    return @[];
  }

  NSMutableArray<BookmarkItemAppleScript*>* bookmarkItems =
      [NSMutableArray arrayWithCapacity:folderNode->children().size()];

  for (const BookmarkNode* node : folderNode->children()) {
    if (!node->is_url()) {
      continue;
    }

    BookmarkItemAppleScript* bookmarkItem =
        [[BookmarkItemAppleScript alloc] initWithBookmarkNode:node];
    [bookmarkItem setContainer:self
                      property:AppleScript::kBookmarkItemsProperty];
    [bookmarkItems addObject:bookmarkItem];
  }

  return bookmarkItems;
}

- (void)insertInBookmarkFolders:(BookmarkFolderAppleScript*)bookmarkFolder {
  const BookmarkNode* folderNode = self.bookmarkNode;
  if (!folderNode) {
    return;
  }

  [self insertFolder:bookmarkFolder
      atBookmarkManagerPosition:folderNode->children().size()];
}

- (void)insertInBookmarkFolders:(BookmarkFolderAppleScript*)bookmarkFolder
                        atIndex:(size_t)index {
  const BookmarkNode* folderNode = self.bookmarkNode;
  if (!folderNode) {
    return;
  }

  std::optional<size_t> position = BookmarkManagerPositionOfChildAt(
      *folderNode, index, ChildKind::kFolder, /*allow_end=*/true);
  if (!position) {
    AppleScript::SetError(AppleScript::Error::kWrongIndex);
    return;
  }

  [self insertFolder:bookmarkFolder atBookmarkManagerPosition:*position];
}

- (void)insertFolder:(BookmarkFolderAppleScript*)bookmarkFolder
    atBookmarkManagerPosition:(size_t)position {
  [bookmarkFolder setContainer:self
                      property:AppleScript::kBookmarkFoldersProperty];

  BookmarkModel* model = self.bookmarkModel;
  if (!model) {
    return;
  }

  const BookmarkNode* folderNode = self.bookmarkNode;
  if (!folderNode) {
    return;
  }

  const BookmarkNode* node = model->AddFolder(
      folderNode, position,
      /*title=*/std::u16string(), /*meta_info=*/nullptr,
      /*creation_time=*/std::nullopt, bookmarkFolder.bookmarkGUID);
  if (!node) {
    AppleScript::SetError(AppleScript::Error::kCreateBookmarkFolder);
    return;
  }

  [bookmarkFolder didCreateBookmarkNode:node];
}

- (void)removeFromBookmarkFoldersAtIndex:(size_t)index {
  [self removeChildAtIndex:index kind:ChildKind::kFolder];
}

- (void)insertInBookmarkItems:(BookmarkItemAppleScript*)bookmarkItem {
  const BookmarkNode* folderNode = self.bookmarkNode;
  if (!folderNode) {
    return;
  }

  [self insertItem:bookmarkItem
      atBookmarkManagerPosition:folderNode->children().size()];
}

- (void)insertInBookmarkItems:(BookmarkItemAppleScript*)bookmarkItem
                      atIndex:(size_t)index {
  const BookmarkNode* folderNode = self.bookmarkNode;
  if (!folderNode) {
    return;
  }

  std::optional<size_t> position = BookmarkManagerPositionOfChildAt(
      *folderNode, index, ChildKind::kItem, /*allow_end=*/true);
  if (!position) {
    AppleScript::SetError(AppleScript::Error::kWrongIndex);
    return;
  }

  [self insertItem:bookmarkItem atBookmarkManagerPosition:*position];
}

- (void)insertItem:(BookmarkItemAppleScript*)bookmarkItem
    atBookmarkManagerPosition:(size_t)position {
  [bookmarkItem setContainer:self property:AppleScript::kBookmarkItemsProperty];

  BookmarkModel* model = self.bookmarkModel;
  if (!model) {
    return;
  }

  const BookmarkNode* folderNode = self.bookmarkNode;
  if (!folderNode) {
    return;
  }

  GURL url(base::SysNSStringToUTF8(bookmarkItem.URL));
  if (!AppleScript::ValidateScriptURL(
          url, AppController.sharedController.lastProfile)) {
    return;
  }

  const BookmarkNode* node =
      model->AddURL(folderNode, position, /*title=*/std::u16string(), url,
                    /*meta_info=*/nullptr, /*creation_time=*/std::nullopt,
                    bookmarkItem.bookmarkGUID, /*added_by_user=*/true);
  if (!node) {
    AppleScript::SetError(AppleScript::Error::kCreateBookmarkItem);
    return;
  }

  [bookmarkItem didCreateBookmarkNode:node];
}

- (void)removeFromBookmarkItemsAtIndex:(size_t)index {
  [self removeChildAtIndex:index kind:ChildKind::kItem];
}

- (void)removeChildAtIndex:(size_t)index kind:(ChildKind)kind {
  BookmarkModel* model = self.bookmarkModel;
  if (!model) {
    return;
  }

  const BookmarkNode* folderNode = self.bookmarkNode;
  if (!folderNode) {
    return;
  }

  std::optional<size_t> position = BookmarkManagerPositionOfChildAt(
      *folderNode, index, kind, /*allow_end=*/false);
  if (!position) {
    AppleScript::SetError(AppleScript::Error::kWrongIndex);
    return;
  }

  model->Remove(folderNode->children()[*position],
                bookmarks::metrics::BookmarkEditSource::kUser, FROM_HERE);
}

@end
