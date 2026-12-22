// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "chrome/browser/ui/cocoa/applescript/bookmark_node_applescript.h"

#import <Foundation/Foundation.h>

#include <cstddef>
#include <optional>

#include "base/check.h"
#include "base/check_op.h"
#include "base/strings/sys_string_conversions.h"
#include "base/uuid.h"
#import "chrome/browser/app_controller_mac.h"
#include "chrome/browser/bookmarks/bookmark_model_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/cocoa/applescript/error_applescript.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/bookmarks/browser/bookmark_node.h"
#include "components/bookmarks/common/bookmark_metrics.h"

using bookmarks::BookmarkModel;
using bookmarks::BookmarkNode;

namespace AppleScript {

bookmarks::BookmarkModel* GetLoadedBookmarkModel() {
  Profile* last_profile = AppController.sharedController.lastProfile;
  if (!last_profile) {
    SetError(Error::kGetProfile);
    return nullptr;
  }

  bookmarks::BookmarkModel* model =
      BookmarkModelFactory::GetForBrowserContext(last_profile);
  if (!model || !model->loaded()) {
    SetError(Error::kBookmarkModelLoad);
    return nullptr;
  }

  return model;
}

}  // namespace AppleScript

@interface BookmarkNodeAppleScript ()

// Contains the temporary title when a user creates a new item with the title
// specified like:
//
//   make new bookmark folder with properties {title:"foo"}
@property(nonatomic, copy) NSString* tempTitle;

@end

@implementation BookmarkNodeAppleScript {
  base::Uuid _bookmarkGUID;
}

@synthesize tempTitle = _tempTitle;

- (instancetype)init {
  if ((self = [super init])) {
    _bookmarkGUID = base::Uuid::GenerateRandomV4();
    self.uniqueID = base::SysUTF8ToNSString(_bookmarkGUID.AsLowercaseString());
    self.tempTitle = @"";
  }
  return self;
}

- (instancetype)initWithBookmarkNode:(const BookmarkNode*)bookmarkNode {
  if (!bookmarkNode) {
    self = nil;
    return nil;
  }

  if ((self = [super init])) {
    _bookmarkGUID = bookmarkNode->uuid();
    self.uniqueID = base::SysUTF8ToNSString(_bookmarkGUID.AsLowercaseString());
  }
  return self;
}

- (base::Uuid)bookmarkGUID {
  return _bookmarkGUID;
}

- (void)didCreateBookmarkNode:(const bookmarks::BookmarkNode*)bookmarkNode {
  CHECK(bookmarkNode);
  CHECK_EQ(bookmarkNode->uuid(), _bookmarkGUID);

  self.title = self.tempTitle;
}

- (const bookmarks::BookmarkNode*)bookmarkNode {
  if (!self.bookmarkModel) {
    return nullptr;
  }

  return self.bookmarkModel->GetNodeByUuid(
      _bookmarkGUID,
      bookmarks::BookmarkModel::NodeTypeForUuidLookup::kLocalOrSyncableNodes);
}

- (NSString*)title {
  const BookmarkNode* bookmarkNode = self.bookmarkNode;
  if (!bookmarkNode) {
    return self.tempTitle;
  }

  return base::SysUTF16ToNSString(bookmarkNode->GetTitle());
}

- (void)setTitle:(NSString*)title {
  if (!self.bookmarkModel) {
    return;
  }

  // If the scripter enters:
  //
  //   make new bookmarks folder with properties {title:"foo"}
  //
  // the node has not yet been created so title is stored in the temp title.
  const BookmarkNode* bookmarkNode = self.bookmarkModel->GetNodeByUuid(
      _bookmarkGUID,
      bookmarks::BookmarkModel::NodeTypeForUuidLookup::kLocalOrSyncableNodes);
  if (!bookmarkNode) {
    self.tempTitle = title;
    return;
  }

  self.bookmarkModel->SetTitle(bookmarkNode, base::SysNSStringToUTF16(title),
                               bookmarks::metrics::BookmarkEditSource::kOther);
}

- (NSNumber*)index {
  const BookmarkNode* bookmarkNode = self.bookmarkNode;
  if (!bookmarkNode) {
    return nil;
  }

  const BookmarkNode* parent = bookmarkNode->parent();
  if (!parent) {
    return nil;
  }

  std::optional<size_t> index = parent->GetIndexOf(bookmarkNode);
  if (!index) {
    return nil;
  }
  // NOTE: AppleScript is 1-Based.
  return @(*index + 1);
}

- (BookmarkModel*)bookmarkModel {
  return AppleScript::GetLoadedBookmarkModel();
}

@end
